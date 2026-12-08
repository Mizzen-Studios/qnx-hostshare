/* QNX source checkpoint only: no replacement or post-worker DMA release. */
#include <signal.h>
#include "exact_child.h"

enum { SPLIT_DMA_SIZE = 16384 };

struct split_identity {
  pci_bdf_t bdf;
  uint8_t ids[12];
};

static pci_bdf_t split_find_device(void) {
  pci_bdf_t bdf = pci_device_find(0, 0x1af4, 0x1049, PCI_CCODE_ANY);
  return bdf == PCI_BDF_NONE ? pci_device_find(0, 0x1af4, 0x1009, PCI_CCODE_ANY) : bdf;
}

static int split_read_identity(pci_bdf_t bdf, struct split_identity *id) {
  /* Vendor/device, revision/class, and subsystem vendor/device. */
  static const unsigned offsets[] = {0, 1, 2, 3, 8, 9, 10, 11, 44, 45, 46, 47};
  if (bdf == PCI_BDF_NONE)
    return -1;
  id->bdf = bdf;
  for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; ++i)
    if (pci_device_cfg_rd8(bdf, offsets[i], &id->ids[i]) != PCI_ERR_OK)
      return -1;
  return id->ids[0] == 0xf4 && id->ids[1] == 0x1a && id->ids[3] == 0x10 &&
         (id->ids[2] == 0x09 || id->ids[2] == 0x49) ? 0 : -1;
}

static int split_dma_matches(const struct adapter *a) {
  off_t physical;
  size_t contiguous;
  return !mem_offset(a->dma, NOFD, SPLIT_DMA_SIZE, &physical, &contiguous) &&
         physical == a->physical && contiguous >= SPLIT_DMA_SIZE;
}

/* Called before any BAR/IRQ/channel is created. Returns in the worker only
 * (0), or in the original process on a pre-fork failure (-1). */
static int split_supervise(const struct adapter *a) {
  sigset_t hold, previous;
  struct sigaction waitable = {0};
  waitable.sa_handler = SIG_DFL;
  if (sigemptyset(&waitable.sa_mask) || sigaction(SIGCHLD, &waitable, NULL) ||
      sigemptyset(&hold) || sigaddset(&hold, SIGTERM) || sigaddset(&hold, SIGINT) ||
      sigaddset(&hold, SIGHUP) || sigaddset(&hold, SIGQUIT) ||
      sigprocmask(SIG_BLOCK, &hold, &previous))
    return -1;
  pid_t worker = fork();
  if (worker < 0)
    return -1;
  if (!worker) {
    if (sigprocmask(SIG_SETMASK, &previous, NULL))
      _exit(1);
    return split_dma_matches(a) ? 0 : -1;
  }
  printf("HOSTSHARE SUPERVISOR_HOLD owner=%ld worker=%ld extent=%d\n",
         (long)getpid(), (long)worker, SPLIT_DMA_SIZE);
  int status;
  if (hs_exact_child(worker, 0, &status) == 1)
    printf("HOSTSHARE SUPERVISOR_REAP worker=%ld exit=%d signal=%d\n", (long)worker,
           WIFEXITED(status) ? WEXITSTATUS(status) : -1,
           WIFSIGNALED(status) ? WTERMSIG(status) : 0);
  else
    printf("HOSTSHARE SUPERVISOR_REAP_UNPROVED worker=%ld errno=%d\n", (long)worker, errno);
  /* An exit status is not exclusive PCI reacquisition, IRQ teardown or
   * independent device readback. No worker status can release this mapping. */
  puts("HOSTSHARE SUPERVISOR_FENCED retain DMA until VM stop");
  for (;;)
    pause();
}
