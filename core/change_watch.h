/* One-shot metadata change detection; the caller owns the notification list. */
#ifndef HS_CHANGE_WATCH_H
#define HS_CHANGE_WATCH_H
#include <stdint.h>

#define HS_WATCH_INTERVAL_MS 100u
struct hs_watch_stamp { uint64_t path, size, mtime_sec; uint32_t version, mtime_nsec; };
struct hs_watch {
  struct hs_watch_stamp baseline;
  uint64_t next_ms;
  int initialized, armed, pending;
};

static inline int hs_watch_tick(struct hs_watch *w, uint64_t now) {
  if (!w->armed || now < w->next_ms)
    return 0;
  w->next_ms = now > UINT64_MAX - HS_WATCH_INTERVAL_MS ? UINT64_MAX
                                                    : now + HS_WATCH_INTERVAL_MS;
  return 1;
}

/* Failed samples cannot alter the last good baseline or synthesize an event. */
static inline int hs_watch_sample(struct hs_watch *w, int valid, struct hs_watch_stamp s) {
  if (!valid || s.mtime_nsec >= 1000000000u)
    return 0;
  if (w->initialized &&
      (w->baseline.path != s.path || w->baseline.size != s.size ||
       w->baseline.mtime_sec != s.mtime_sec || w->baseline.mtime_nsec != s.mtime_nsec ||
       w->baseline.version != s.version))
    w->pending = 1;
  w->baseline = s;
  w->initialized = 1;
  return w->pending;
}

/* Initial metadata is not a change. Rearm preserves the last delivered stamp,
 * so an edit between delivery and rearm is detected at the next sample. */
static inline void hs_watch_arm(struct hs_watch *w, uint64_t now) {
  w->armed = 1;
  w->next_ms = now;
}

static inline int hs_watch_take(struct hs_watch *w) {
  if (!w->armed || !w->pending)
    return 0;
  w->armed = w->pending = 0;
  return 1;
}
#endif
