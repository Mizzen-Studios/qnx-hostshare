#define _POSIX_C_SOURCE 200809L
#include "rpc_worker.h"
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <unistd.h>

static int isolate(void) { return 0; } /* Native ability/UID changes need QNX. */

int main(void) {
  assert(signal(SIGPIPE, SIG_IGN) != SIG_ERR);
  struct hs_worker_link l = {.fd=-1};
  assert(!hs_worker_open(&l, isolate));
  pid_t owner = getpid(), factory = l.factory;
  uint8_t request[HS_IPC_MAX], body[16] = {1};
  for (unsigned n = 1; n <= 21; ++n) {
    size_t size;
    assert(!hs_ipc_request(request, &size, 1, n, 116, (uint16_t)n, body, sizeof body));
    assert(!hs_worker_validate(&l, request, size, 1, n));
    assert(hs_worker_validate(&l, request, size, 1, n+1));
    assert(l.epoch == n && getpid() == owner && l.factory == factory);
    if (n != 21) {
      pid_t old = l.worker;
      assert(!hs_worker_rotate(&l) && l.worker != old);
      assert(l.last_reaped == old && l.last_signal == SIGKILL);
    }
  }
  assert(!hs_worker_close(&l));
  puts("HOST ONLY: " HS_R2_SCOPE);
}
