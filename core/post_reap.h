#ifndef HS_POST_REAP_H
#define HS_POST_REAP_H

#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>

/* Single-use, supervisor-private inputs. Never populate from worker messages.
 * An attempt ID is unique within the retaining supervisor's lifetime. */
struct hs_reap_scope {
  uint64_t attempt, generation;
  pid_t worker;
};
struct hs_reap_target {
  uint64_t physical, length;
  uint32_t bdf;
  uint8_t config[12];
};
struct hs_irq_owner {
  uint64_t attachment, route; /* platform-issued lifetime identities */
};
struct hs_reap_expected {
  struct hs_reap_scope scope;
  struct hs_reap_target target;
  struct hs_irq_owner irq;
  uint64_t reaped_at, deadline;
};
struct hs_pci_readback {
  struct hs_reap_scope scope;
  struct hs_reap_target target;
  uint64_t acquired_at, decode_at, reset_at, status_at, queue_at, command_at;
  int exclusive, custody_continuous;
  /* Independent config/MMIO reads, not write echoes; queue_status is
   * device status sampled again after the queue-0 readback. */
  unsigned decode_command, status, queue_select, queue_enable, queue_status, command;
};
struct hs_irq_readback {
  struct hs_reap_scope scope;
  struct hs_reap_target target;
  struct hs_irq_owner old;
  uint64_t checked_at;
  int kernel_detached, route_retired;
};
struct hs_fresh_peer {
  struct hs_reap_scope scope; /* same attempt, next generation, new worker */
  uint64_t process_instance, endpoint_instance;
  int channel;
};
enum hs_reap_gate {
  HS_REAP_DENIED = 1, HS_PCI_UNPROVED = 2, HS_IRQ_UNPROVED = 4
};

static inline int hs_scope_equal(struct hs_reap_scope a, struct hs_reap_scope b) {
  return a.attempt == b.attempt && a.generation == b.generation && a.worker == b.worker;
}
static inline int hs_target_equal(const struct hs_reap_target *a,
                                  const struct hs_reap_target *b) {
  return a->bdf == b->bdf && a->physical == b->physical && a->length == b->length &&
         !memcmp(a->config, b->config, sizeof a->config);
}

/* Both evidence sources are mandatory and independent. A PCI config readback
 * cannot satisfy the IRQ check. Strict monotonic ordering intentionally
 * rejects ties; use a sufficiently fine monotonic clock. A zero result only
 * validates inputs, never authorizes a native restart, DMA reuse or release. */
static inline unsigned hs_post_reap_check(
    const struct hs_reap_expected *e, int exact_wait, int terminal_signal,
    int supervisor_signaled_while_parked, uint64_t now,
    const struct hs_pci_readback *pci, const struct hs_irq_readback *irq) {
  if (!e || exact_wait != 1 || terminal_signal != SIGKILL ||
      !supervisor_signaled_while_parked || e->scope.worker <= 0 ||
      !e->scope.attempt || !e->scope.generation || e->scope.generation == UINT64_MAX ||
      !e->target.length || !e->reaped_at || e->reaped_at >= now || now > e->deadline)
    return HS_REAP_DENIED;

  /* PCI Command: memory-space decode must bracket the MMIO observations;
   * a zero-filled read with decode disabled is not evidence of reset. */
  const unsigned memory_space = 2u, bus_master = 4u;
  unsigned bad = 0;
  if (!pci || !hs_scope_equal(e->scope, pci->scope) ||
      !hs_target_equal(&e->target, &pci->target) || pci->exclusive != 1 ||
      pci->custody_continuous != 1 ||
      !(e->reaped_at < pci->acquired_at && pci->acquired_at < pci->decode_at &&
        pci->decode_at < pci->reset_at && pci->reset_at < pci->status_at &&
        pci->status_at < pci->queue_at && pci->queue_at < pci->command_at &&
        pci->command_at <= now) ||
      !(pci->decode_command & memory_space) || !(pci->command & memory_space) ||
      pci->status || pci->queue_select || pci->queue_enable || pci->queue_status ||
      (pci->command & bus_master))
    bad |= HS_PCI_UNPROVED;
  if (!irq || !hs_scope_equal(e->scope, irq->scope) ||
      !hs_target_equal(&e->target, &irq->target) ||
      !e->irq.attachment || !e->irq.route || irq->old.attachment != e->irq.attachment ||
      irq->old.route != e->irq.route || irq->kernel_detached != 1 ||
      irq->route_retired != 1 || irq->checked_at <= e->reaped_at || irq->checked_at > now)
    bad |= HS_IRQ_UNPROVED;
  return bad;
}

/* Provisioned by the supervisor; observed must come from the authenticated
 * transport, not wire claims. An endpoint instance distinguishes reissued
 * channel numbers. PID or generation alone cannot identify a fresh peer. */
static inline int hs_fresh_peer_check(const struct hs_fresh_peer *retired,
    const struct hs_fresh_peer *expected, const struct hs_fresh_peer *observed) {
  if (!retired || !expected || !observed || !retired->scope.attempt ||
      retired->scope.worker <= 0 || !retired->scope.generation ||
      retired->scope.generation == UINT64_MAX || !retired->process_instance ||
      !retired->endpoint_instance || retired->channel < 0)
    return 0;
  return expected->scope.attempt == retired->scope.attempt &&
         expected->scope.generation == retired->scope.generation + 1 &&
         expected->scope.worker > 0 && expected->scope.worker != retired->scope.worker &&
         expected->process_instance && expected->process_instance != retired->process_instance &&
         expected->endpoint_instance && expected->endpoint_instance != retired->endpoint_instance &&
         expected->channel >= 0 &&
         hs_scope_equal(expected->scope, observed->scope) &&
         expected->process_instance == observed->process_instance &&
         expected->endpoint_instance == observed->endpoint_instance &&
         expected->channel == observed->channel;
}
#endif
