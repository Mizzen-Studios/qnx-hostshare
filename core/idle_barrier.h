/* One attempt per private shared mapping. No transition reopens admission. */
#ifndef HS_IDLE_BARRIER_H
#define HS_IDLE_BARRIER_H
#include <stdint.h>
#include <stdatomic.h>
#include <sys/types.h>

_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "barrier requires lock-free shared atomics");
enum hs_idle_phase { HS_WARMUP, HS_OPEN, HS_HANDLER, HS_DRAIN_HANDLER,
                     HS_DRAIN, HS_FRONT_IDLE, HS_WORKER_PARKED, HS_FENCED };
struct hs_idle {
  atomic_int phase;
  pid_t worker, frontend;
  uint64_t generation, serial;
  uint16_t submitted, device_used, consumed;
};
static inline int hs_idle_phase(const struct hs_idle *b) {
  return atomic_load(&b->phase);
}
static inline int hs_idle_move(struct hs_idle *b, int from, int to) {
  return atomic_compare_exchange_strong(&b->phase, &from, to);
}
static inline void hs_idle_fence(struct hs_idle *b) {
  atomic_store(&b->phase, HS_FENCED);
}
static inline int hs_idle_request(struct hs_idle *b) {
  for (;;) {
    int p = hs_idle_phase(b);
    if (p != HS_OPEN && p != HS_HANDLER) {
      hs_idle_fence(b);
      return 0;
    }
    if (hs_idle_move(b, p, p == HS_OPEN ? HS_DRAIN : HS_DRAIN_HANDLER))
      return 1;
  }
}
static inline void hs_idle_handler_done(struct hs_idle *b) {
  if (!hs_idle_move(b, HS_HANDLER, HS_OPEN))
    hs_idle_move(b, HS_DRAIN_HANDLER, HS_DRAIN);
}
/* Called only by the recorded frontend at the single dispatch boundary. */
static inline int hs_idle_front(struct hs_idle *b, pid_t pid, int healthy,
                               uint64_t serial) {
  if (hs_idle_phase(b) != HS_DRAIN)
    return 0;
  if (!healthy || pid <= 0 || b->frontend != pid || !serial) {
    hs_idle_fence(b);
    return 0;
  }
  b->serial = serial;
  return hs_idle_move(b, HS_DRAIN, HS_FRONT_IDLE);
}
/* Called only by the recorded worker after its final reply. */
static inline int hs_idle_worker(struct hs_idle *b, pid_t pid, int healthy,
                                 uint64_t generation, uint64_t serial,
                                 uint16_t submitted, uint16_t available,
                                 uint16_t used, uint16_t consumed) {
  if (hs_idle_phase(b) != HS_FRONT_IDLE)
    return 0;
  if (!healthy || pid <= 0 || pid != b->worker || generation != b->generation ||
      serial != b->serial || submitted != available || available != used ||
      used != consumed) {
    hs_idle_fence(b);
    return 0;
  }
  b->submitted = submitted;
  b->device_used = used;
  b->consumed = consumed;
  return hs_idle_move(b, HS_FRONT_IDLE, HS_WORKER_PARKED);
}
#endif
