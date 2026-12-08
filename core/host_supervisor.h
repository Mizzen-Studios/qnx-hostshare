/* Linux host reference only. Never link into the QNX mount. */
#ifndef HS_HOST_SUPERVISOR_H
#define HS_HOST_SUPERVISOR_H
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

struct hs_host_extent {
  uint64_t pci_identity; /* Host fixture's canonical device identity. */
  uintptr_t dma_identity; /* Host mapping identity, NOT a physical address. */
  size_t length;
};
enum {
  HS_HOST_EXCLUSIVE = 1u, HS_HOST_IRQ_GONE = 2u, HS_HOST_RESET = 4u,
  HS_HOST_QUEUE_OFF = 8u, HS_HOST_MASTER_OFF = 16u,
  HS_HOST_ALL = 31u
};
struct hs_host_proof {
  struct hs_host_extent extent;
  unsigned checks;
};
enum hs_host_phase {
  HS_HOST_NEW, HS_HOST_STAGING, HS_HOST_LIVE, HS_HOST_REAPED, HS_HOST_FENCED
};
struct hs_host_supervisor {
  void *dma;
  struct hs_host_extent extent;
  pid_t owner, child;
  uid_t uid;
  gid_t gid;
  int fd;
  uint64_t generation;
  enum hs_host_phase phase;
};

/* Single-threaded dedicated supervisor process; sole waiter and stable
 * credentials, no SIGCHLD autoreap. Successful init retains the locked
 * shared mapping for process lifetime; this host model has no release API.
 * Do not copy or mutate the supervisor state after init. */
int hs_host_init(struct hs_host_supervisor *, size_t, uint64_t);
/* 1 = exact terminal reap, 0 = still live, -1 = unproved/error (fenced).
 * A fenced child may still be collected without permitting a restart. */
int hs_host_reap(struct hs_host_supervisor *);

/* Probe is trusted supervisor/platform code, never a worker report; it must
 * observe the quiescence checks without touching the ring. Worker runs only
 * after the private control handshake. Attach is trusted VERSION/ATTACH
 * verification on the staged endpoint, and must enforce its own deadline.
 * No retries on failure; a rejected attempt keeps the allocation pinned. */
typedef int (*hs_host_probe_fn)(void *, struct hs_host_proof *);
typedef int (*hs_host_worker_fn)(int, void *, size_t, uint64_t, void *);
typedef int (*hs_host_attach_fn)(int, pid_t, uint64_t, void *);
/* Exact-length packet with kernel credentials for the intended peer.
 * Rejects passed descriptors and truncation. Output valid only on success. */
int hs_host_receive(int, pid_t, uid_t, gid_t, void *, size_t);
int hs_host_stage(struct hs_host_supervisor *, hs_host_probe_fn,
                  hs_host_worker_fn, hs_host_attach_fn, void *);
#endif
