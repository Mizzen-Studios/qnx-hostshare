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
static pid_t split_owner;
static pid_t split_supervised_front;
static int split_start[2] = {-1, -1}, split_lifeline[2] = {-1, -1};
/* Only the frontend holds the write end, for its full process lifetime.
 * No data is sent. An error, EOF or unexpected data denies further service. */
struct split_start_frame { pid_t worker; int channel; };
static int split_frontend(const struct hs_options *, const struct adapter *, pid_t, int);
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
  atomic_init(&split_idle->endpoint_checked, 0);
  split_owner = getpid();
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
static int split_idle_observe(const struct adapter *a, pid_t worker, pid_t frontend,
                              int *status) {
  uint64_t start, now;
  int requested = 0, result = 0;
  const char *reason;
  reason = "deadline-or-clock";
  if (split_idle_now(&start))
    goto fence;
  while (!split_idle_now(&now) && now - start < (requested ? 10000u : 60000u)) {
    if (hs_lifeline_check(split_lifeline[0]) != HS_LIFE_OPEN) {
      reason = "frontend-lost";
      goto fence;
    }
    /* Do not release the worker PID until the frontend no longer needs
     * numeric PID lookup to establish the initial coid. */
    if (atomic_load(&split_idle->endpoint_checked))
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
      if (!requested || split_idle->worker != worker || split_idle->frontend != frontend ||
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
static int split_supervise(const struct adapter *a, const struct split_identity *pinned,
                           const struct hs_options *options) {
  sigset_t hold, previous;
  struct sigaction waitable = {0};
  waitable.sa_handler = SIG_DFL;
  if (sigemptyset(&waitable.sa_mask) || sigaction(SIGCHLD, &waitable, NULL) ||
      sigemptyset(&hold) || sigaddset(&hold, SIGTERM) || sigaddset(&hold, SIGINT) ||
      sigaddset(&hold, SIGHUP) || sigaddset(&hold, SIGQUIT) ||
      sigprocmask(SIG_BLOCK, &hold, &previous))
    return -1;
  if (split_idle) {
    if (pipe(split_start) || pipe(split_lifeline) ||
        fcntl(split_lifeline[0], F_SETFL, O_NONBLOCK) < 0)
      return -1;
    split_supervised_front = fork();
    if (split_supervised_front < 0) {
      close(split_start[0]);
      close(split_start[1]);
      return -1;
    }
    if (!split_supervised_front) {
      close(STDIN_FILENO);
      close(split_start[1]);
      close(split_lifeline[0]);
      if (sigprocmask(SIG_SETMASK, &previous, NULL))
        _exit(1);
      _exit(split_frontend(options, a, 0, split_start[0]));
    }
    close(split_start[0]);
    split_start[0] = -1;
    close(split_lifeline[1]);
  }
  pid_t worker = fork();
  if (worker < 0) {
    if (split_idle) {
      hs_idle_fence(split_idle);
      close(split_start[1]);
      int front_status;
      hs_exact_child(split_supervised_front, 0, &front_status);
    }
    return -1;
  }
  if (!worker) {
    if (sigprocmask(SIG_SETMASK, &previous, NULL))
      _exit(1);
    if (split_idle) {
      close(STDIN_FILENO);
      split_idle->worker = getpid();
    }
    return split_dma_matches(a) ? 0 : -1;
  }
  printf("HOSTSHARE SUPERVISOR_HOLD owner=%ld worker=%ld frontend=%ld extent=%d\n",
         (long)getpid(), (long)worker, (long)split_supervised_front, SPLIT_DMA_SIZE);
  int status, front_result = 0;
  if (split_idle)
    close(split_start[1]);
  int observed = split_idle ?
      split_idle_observe(a, worker, split_supervised_front, &status) : 0;
  if (split_idle) {
    /* Neither numeric PID may be recycled while its sibling might use
     * it to establish the link. Once connected, the coid is not reopened. */
    while (!observed) {
      if (hs_lifeline_check(split_lifeline[0]) == HS_LIFE_CLOSED || atomic_load(&split_idle->endpoint_checked))
        observed = hs_exact_child(worker, WNOHANG, &status);
      if (!observed)
        poll(NULL, 0, 100);
    }
    /* Keep the frontend PID reserved even if worker reap ownership is
     * uncertain: an unproved/live worker might still match that PID. */
    if (observed != 1)
      front_result = -1;
  }
  if (!observed)
    observed = hs_exact_child(worker, 0, &status);
  if (observed == 1)
    printf("HOSTSHARE SUPERVISOR_REAP worker=%ld exit=%d signal=%d\n", (long)worker,
           WIFEXITED(status) ? WEXITSTATUS(status) : -1,
           WIFSIGNALED(status) ? WTERMSIG(status) : 0);
  else
    printf("HOSTSHARE SUPERVISOR_REAP_UNPROVED worker=%ld errno=%d\n", (long)worker, errno);
  if (split_idle) {
    if (observed == 1) {
      struct split_identity actual;
      pci_cmd_t cmd;
      /* Read-only diagnostics, deliberately NOT exclusive PCI/reset/IRQ proof. */
      int device = !split_read_identity(pinned->bdf, &actual) &&
                   !memcmp(actual.ids, pinned->ids, sizeof pinned->ids);
      int command = device && pci_device_read_cmd(pinned->bdf, &cmd) == PCI_ERR_OK;
      printf("HOSTSHARE POST_REAP_SAMPLE extent_matches=%d device_matches=%d bus_master=%d\n",
             split_dma_matches(a), device, command ? !!(cmd & 4) : -1);
    }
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
  while (split_idle && !front_result) {
    int front_status;
    front_result = hs_exact_child(split_supervised_front, WNOHANG, &front_status);
    if (!front_result)
      poll(NULL, 0, 100);
    else if (front_result == 1)
      printf("HOSTSHARE SUPERVISOR_FRONT_REAP frontend=%ld exit=%d signal=%d\n",
             (long)split_supervised_front,
             WIFEXITED(front_status) ? WEXITSTATUS(front_status) : -1,
             WIFSIGNALED(front_status) ? WTERMSIG(front_status) : 0);
  }
  /* No path releases this mapping or creates a replacement. */
  puts("HOSTSHARE SUPERVISOR_FENCED retain DMA until VM stop");
  for (;;)
    pause();
}
