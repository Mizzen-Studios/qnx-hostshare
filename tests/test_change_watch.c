#include "change_watch.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
  struct hs_watch w = {0};
  struct hs_watch_stamp sample = {.path=1,.size=10,.mtime_sec=2};
  assert(!hs_watch_tick(&w, 0));
  hs_watch_arm(&w, 0);
  assert(hs_watch_tick(&w, 0));
  assert(!hs_watch_sample(&w, 1, sample) && !hs_watch_take(&w));
  for (uint64_t t = 100; t <= 500; t += 100) {
    assert(!hs_watch_tick(&w, t-1) && hs_watch_tick(&w, t));
    if (t == 100) ++sample.version;
    if (t == 200) ++sample.size;
    if (t == 300) ++sample.mtime_sec;
    if (t == 400) ++sample.mtime_nsec;
    if (t == 500) ++sample.path;
    assert(!hs_watch_sample(&w, 0, sample));
    assert(hs_watch_sample(&w, 1, sample));
    assert(hs_watch_take(&w) && !hs_watch_take(&w) && !hs_watch_tick(&w, t));
    hs_watch_arm(&w, t + 100);
  }
  for (uint64_t t = 600; t < 30600; t += 100) {
    assert(hs_watch_tick(&w, t));
    assert(!hs_watch_sample(&w, 1, sample) && !hs_watch_take(&w));
  }
  /* A change while disarmed must be found after the next arm; invalid
   * nanoseconds must not replace the previous good stamp. */
  ++sample.version;
  assert(hs_watch_tick(&w, 30600) && hs_watch_sample(&w, 1, sample));
  assert(hs_watch_take(&w));
  ++sample.version;
  assert(!hs_watch_tick(&w, 30800) && !hs_watch_take(&w));
  hs_watch_arm(&w, 30800);
  assert(hs_watch_tick(&w, 30800));
  struct hs_watch_stamp invalid = sample;
  invalid.mtime_nsec = 1000000000u;
  assert(!hs_watch_sample(&w, 1, invalid) && !hs_watch_take(&w));
  assert(!hs_watch_tick(&w, 30899) && hs_watch_tick(&w, 30900));
  assert(hs_watch_sample(&w, 1, sample) && hs_watch_take(&w));
  hs_watch_arm(&w, 31000);
  assert(hs_watch_tick(&w, 31000));
  assert(!hs_watch_sample(&w, 1, sample) && !hs_watch_take(&w));
  puts("F2 HOST ONLY: five metadata edits, five events, simulated 30s idle without events");
}
