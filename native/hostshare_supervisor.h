/* QNX source checkpoint only: no replacement or post-worker DMA release. */
#include <signal.h>
#include <poll.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "idle_barrier.h"
#include "post_reap.h"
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

/* Single-use control pipe on stdin, inherited from a trusted launcher.
 * No reader grant, worker signal, migration or PCI actions in this checkpoint. */
static struct hs_idle *split_idle;
static int split_idle_prepare(void) {
  struct stat st;
  int flags = fcntl(STDIN_FILENO, F_GETFL);
  if (flags < 0 || (flags & O_ACCMODE) != O_RDONLY ||
      fstat(STDIN_FILENO, &st) || !S_ISFIFO(st.st_mode) ||
      fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK) < 0)
    return -1;
  void *mem = mmap(NULL, sizeof *split_idle, PROT_READ | PROT_WRITE,
                   MAP_SHARED | MAP_ANON, NOFD, 0);
  if (mem == MAP_FAILED)
    return -1;
  split_idle = mem;
  atomic_init(&split_idle->phase, HS_WARMUP);
  split_idle->generation = 1;
  return 0;
}

static int split_idle_now(uint64_t *ms) {
  struct timespec t;
  if (clock_gettime(CLOCK_MONOTONIC, &t))
    return -1;
  *ms = (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
  return 0;
}

/* Returns 0 without reaping, or the exact wait result if ownership changed. */
static int split_idle_observe(const struct adapter *a, pid_t worker, int *status) {
  uint64_t start, now;
  int requested = 0, result = 0;
  const char *reason;
  reason = "deadline-or-clock";
  if (split_idle_now(&start))
    goto fence;
  while (!split_idle_now(&now) && now - start < (requested ? 10000u : 60000u)) {
    result = hs_exact_child(worker, WNOHANG, status);
    if (result) {
      reason = "worker-lost";
      goto fence;
    }
    struct pollfd control = {STDIN_FILENO, POLLIN, 0};
    int ready = poll(&control, 1, 25);
    if (ready < 0 && errno == EINTR)
      continue;
    if (split_idle_now(&now) || now - start >= (requested ? 10000u : 60000u))
      goto fence;
    if (ready) {
      char token[2];
      if (ready < 0 || !(control.revents & POLLIN) ||
          read(STDIN_FILENO, token, sizeof token) != 1 || token[0] != 'R' ||
          requested || !hs_idle_request(split_idle)) {
        reason = "invalid-or-duplicate-control";
        goto fence;
      }
      requested = 1;
      start = now;
    }
    int phase = hs_idle_phase(split_idle);
    if (phase == HS_FENCED) {
      reason = "peer-fence";
      goto fence;
    }
    if (phase == HS_WORKER_PARKED) {
      if (!requested || split_idle->worker != worker || split_idle->frontend <= 0 ||
          split_idle->generation != 1 || !split_dma_matches(a)) {
        reason = "identity-or-dma";
        goto fence;
      }
      printf("HOSTSHARE IDLE_PARKED frontend=%ld worker=%ld generation=1 "
             "serial=%llu submitted=%u used=%u consumed=%u monotonic_ms=%llu\n",
             (long)split_idle->frontend, (long)worker,
             (unsigned long long)split_idle->serial, (unsigned)split_idle->submitted,
             (unsigned)split_idle->device_used, (unsigned)split_idle->consumed,
             (unsigned long long)now);
      reason = "native-replacement-proof-unavailable";
      goto fence;
    }
  }
fence:
  hs_idle_fence(split_idle);
  close(STDIN_FILENO);
  printf("HOSTSHARE IDLE_FENCED reason=%s\n", reason);
  return result;
}

/* Called before any BAR/IRQ/channel is created. Returns in the worker only
 * (0), or in the original process on a pre-fork failure (-1). */
static int split_supervise(const struct adapter *a, const struct split_identity *pinned) {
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
    if (split_idle) {
      close(STDIN_FILENO);
      split_idle->worker = getpid();
    }
    return split_dma_matches(a) ? 0 : -1;
  }
  printf("HOSTSHARE SUPERVISOR_HOLD owner=%ld worker=%ld extent=%d\n",
         (long)getpid(), (long)worker, SPLIT_DMA_SIZE);
  int status;
  int observed = split_idle ? split_idle_observe(a, worker, &status) : 0;
  if (!observed)
    observed = hs_exact_child(worker, 0, &status);
  if (observed == 1)
    printf("HOSTSHARE SUPERVISOR_REAP worker=%ld exit=%d signal=%d\n", (long)worker,
           WIFEXITED(status) ? WEXITSTATUS(status) : -1,
           WIFSIGNALED(status) ? WTERMSIG(status) : 0);
  else
    printf("HOSTSHARE SUPERVISOR_REAP_UNPROVED worker=%ld errno=%d\n", (long)worker, errno);
  if (split_idle) {
    /* No supervisor-issued signal or independent evidence providers exist.
     * Do not manufacture any of them from a worker exit, shared fields or logs. */
    struct hs_reap_expected expected = {
      .scope = {.worker = worker, .generation = 1},
      .target = {.bdf = pinned->bdf, .physical = a->physical, .length = SPLIT_DMA_SIZE},
    };
    memcpy(expected.target.config, pinned->ids, sizeof expected.target.config);
    int terminal_signal = observed == 1 && WIFSIGNALED(status) ? WTERMSIG(status) : 0;
    unsigned gate = hs_post_reap_check(&expected, observed, terminal_signal,
                                       0, 0, NULL, NULL);
    printf("HOSTSHARE POST_REAP_FENCED gate=%u pci=unavailable irq=unavailable "
           "fresh_peer=unavailable\n", gate);
  }
  /* No path releases this mapping or creates a replacement. */
  puts("HOSTSHARE SUPERVISOR_FENCED retain DMA until VM stop");
  for (;;)
    pause();
}
