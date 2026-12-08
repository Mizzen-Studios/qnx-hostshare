#include <assert.h>
#include "post_reap.h"

int main(void) {
  const struct hs_reap_expected e = {
    .scope = {13, 2, 30}, .target = {0x10000, 16384, 123, {0xf4, 0x1a}},
    .irq = {17, 8}, .reaped_at = 10, .deadline = 100,
  };
  const struct hs_pci_readback pci = {
    .scope = e.scope, .target = e.target, .acquired_at = 11, .decode_at = 12,
    .reset_at = 13, .status_at = 14,
    .queue_at = 15, .command_at = 16, .exclusive = 1, .custody_continuous = 1,
    .decode_command = 6, .command = 3,
  };
  const struct hs_irq_readback irq = {
    .scope = e.scope, .target = e.target, .old = e.irq,
    .checked_at = 15, .kernel_detached = 1, .route_retired = 1,
  };
#define CHECK(p, i) hs_post_reap_check(&e, 1, SIGKILL, 1, 20, (p), (i))
  assert(CHECK(&pci, &irq) == 0);
  assert(CHECK(&pci, NULL) == HS_IRQ_UNPROVED);
  assert(CHECK(NULL, &irq) == HS_PCI_UNPROVED);
  assert(CHECK(NULL, NULL) == (HS_PCI_UNPROVED | HS_IRQ_UNPROVED));
  assert(hs_post_reap_check(&e, -1, SIGKILL, 1, 20, &pci, &irq) == HS_REAP_DENIED);
  assert(hs_post_reap_check(&e, 0, SIGKILL, 1, 20, &pci, &irq) == HS_REAP_DENIED);
  assert(hs_post_reap_check(&e, 1, 0, 1, 20, &pci, &irq) == HS_REAP_DENIED);
  assert(hs_post_reap_check(&e, 1, SIGKILL, 0, 20, &pci, &irq) == HS_REAP_DENIED);
  assert(hs_post_reap_check(&e, 1, SIGKILL, 1, 101, &pci, &irq) == HS_REAP_DENIED);
#define BAD_PCI(field, value) do { \
  struct hs_pci_readback bad = pci; bad.field = (value); \
  assert(CHECK(&bad, &irq) == HS_PCI_UNPROVED); \
} while (0)
  BAD_PCI(scope.attempt, 12); BAD_PCI(scope.generation, 1); BAD_PCI(scope.worker, 31);
  BAD_PCI(target.bdf, 124); BAD_PCI(target.config[1], 0);
  BAD_PCI(target.physical, 0x11000); BAD_PCI(target.length, 16385);
  BAD_PCI(exclusive, 0); BAD_PCI(custody_continuous, 0);
  BAD_PCI(acquired_at, 10); BAD_PCI(decode_at, 11); BAD_PCI(reset_at, 12);
  BAD_PCI(reset_at, 0); BAD_PCI(status_at, 13); BAD_PCI(queue_at, 14);
  BAD_PCI(command_at, 15); BAD_PCI(command_at, 21);
  BAD_PCI(decode_command, 4); BAD_PCI(command, 0); BAD_PCI(command, 7);
  BAD_PCI(status, 1); BAD_PCI(queue_select, 1); BAD_PCI(queue_enable, 1); BAD_PCI(queue_status, 1);
#define BAD_IRQ(field, value) do { \
  struct hs_irq_readback bad = irq; bad.field = (value); \
  assert(CHECK(&pci, &bad) == HS_IRQ_UNPROVED); \
} while (0)
  BAD_IRQ(scope.attempt, 12); BAD_IRQ(scope.generation, 1); BAD_IRQ(scope.worker, 31);
  BAD_IRQ(target.bdf, 1234); BAD_IRQ(old.attachment, 18); BAD_IRQ(old.route, 9);
  BAD_IRQ(checked_at, 10); BAD_IRQ(checked_at, 21);
  BAD_IRQ(kernel_detached, 0); BAD_IRQ(route_retired, 0);

  const struct hs_fresh_peer retired = {.scope = e.scope, .process_instance = 9,
                                        .endpoint_instance = 10, .channel = 0};
  const struct hs_fresh_peer next = {.scope = {13, 3, 31}, .process_instance = 98,
                                     .endpoint_instance = 99, .channel = 0};
  assert(hs_fresh_peer_check(&retired, &next, &next));
  assert(!hs_fresh_peer_check(&retired, &next, NULL));
#define BAD_PEER(field, value) do { \
  struct hs_fresh_peer bad = next; bad.field = (value); \
  assert(!hs_fresh_peer_check(&retired, &next, &bad)); \
} while (0)
  BAD_PEER(scope.attempt, 12); BAD_PEER(scope.generation, 2); BAD_PEER(scope.worker, 30);
  BAD_PEER(process_instance, 97); BAD_PEER(endpoint_instance, 98); BAD_PEER(channel, 1);
  struct hs_fresh_peer bad = next;
  bad.scope.worker = e.scope.worker;
  assert(!hs_fresh_peer_check(&retired, &bad, &bad));
  bad = next;
  bad.scope.generation++;
  assert(!hs_fresh_peer_check(&retired, &bad, &bad));
  bad = next;
  bad.endpoint_instance = 0;
  assert(!hs_fresh_peer_check(&retired, &bad, &bad));
  bad = next;
  bad.process_instance = retired.process_instance;
  assert(!hs_fresh_peer_check(&retired, &bad, &bad));
  bad = next;
  bad.endpoint_instance = retired.endpoint_instance;
  assert(!hs_fresh_peer_check(&retired, &bad, &bad));
  struct hs_fresh_peer exhausted = retired;
  exhausted.scope.generation = UINT64_MAX;
  assert(!hs_fresh_peer_check(&exhausted, &next, &next));
  return 0;
}
