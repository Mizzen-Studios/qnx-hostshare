#include "idle_barrier.h"
#include "exact_child.h"
#include <assert.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

static void init(struct hs_idle *b) {
  atomic_init(&b->phase, HS_WARMUP);
  atomic_init(&b->endpoint_checked, 0);
  b->worker = 2;
  b->frontend = 3;
  b->generation = 1;
}

static void drain(struct hs_idle *b) {
  init(b);
  assert(hs_idle_move(b, HS_WARMUP, HS_OPEN));
  assert(hs_idle_move(b, HS_OPEN, HS_HANDLER));
  assert(hs_idle_request(b));
  assert(hs_idle_phase(b) == HS_DRAIN_HANDLER);
  assert(!hs_idle_front(b, 3, 1, 42));
  assert(!hs_idle_move(b, HS_OPEN, HS_HANDLER));
  hs_idle_handler_done(b);
  assert(hs_idle_phase(b) == HS_DRAIN);
}

static void lifeline(void) {
  int fd[2], status;
  assert(pipe(fd) == 0);
  assert(fcntl(fd[0], F_SETFL, O_NONBLOCK) == 0);
  assert(hs_lifeline_check(-1) == HS_LIFE_INVALID);
  assert(hs_lifeline_check(fd[0]) == HS_LIFE_OPEN);
  assert(write(fd[1], "x", 1) == 1);
  assert(hs_lifeline_check(fd[0]) == HS_LIFE_INVALID);
  pid_t child = fork();
  assert(child >= 0);
  if (!child) {
    close(fd[0]);
    _exit(0);
  }
  close(fd[1]);
  assert(hs_exact_child(child, 0, &status) == 1 && WIFEXITED(status));
  assert(hs_lifeline_check(fd[0]) == HS_LIFE_CLOSED);
  close(fd[0]);
}
int main(void) {
  lifeline();
  struct hs_idle b = {0};
  init(&b);
  assert(!hs_idle_request(&b));
  assert(!hs_idle_move(&b, HS_WARMUP, HS_OPEN));
  drain(&b);
  assert(!hs_idle_request(&b));
  assert(!hs_idle_front(&b, 3, 1, 42));
  assert(hs_idle_phase(&b) == HS_FENCED);
  drain(&b);
  assert(!hs_idle_front(&b, 4, 1, 42));
  assert(hs_idle_phase(&b) == HS_FENCED);
  drain(&b);
  assert(!hs_idle_front(&b, 3, 0, 42));
  assert(hs_idle_phase(&b) == HS_FENCED);
  for (int bad = 0; bad < 7; ++bad) {
    drain(&b);
    assert(hs_idle_front(&b, 3, 1, 42));
    assert(!hs_idle_worker(&b, 2 + (bad == 0), bad != 1, 1 + (bad == 2),
                           42 + (bad == 3), 0, bad == 4, bad == 5, bad == 6));
    assert(hs_idle_phase(&b) == HS_FENCED);
    assert(!hs_idle_worker(&b, 2, 1, 1, 42, 0, 0, 0, 0));
  }
  drain(&b);
  assert(hs_idle_front(&b, 3, 1, 42));
  hs_idle_fence(&b); /* concurrent traffic or timeout wins before park */
  assert(!hs_idle_worker(&b, 2, 1, 1, 42, 0, 0, 0, 0));
  assert(!hs_idle_move(&b, HS_OPEN, HS_HANDLER));

  struct hs_idle *shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE,
                                MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  assert(shared != MAP_FAILED);
  init(shared);
  int go[2], ack[2];
  assert(!pipe(go) && !pipe(ack));
  pid_t worker = fork();
  assert(worker >= 0);
  char token;
  if (!worker) {
    close(go[1]);
    close(ack[0]);
    assert(read(go[0], &token, 1) == 1);
    assert(hs_idle_worker(shared, getpid(), 1, 1, 42, UINT16_MAX, UINT16_MAX,
                          UINT16_MAX, UINT16_MAX));
    assert(write(ack[1], "P", 1) == 1);
    _exit(0);
  }
  close(go[0]);
  close(ack[1]);
  shared->worker = worker;
  shared->frontend = getpid();
  assert(hs_idle_move(shared, HS_WARMUP, HS_OPEN));
  assert(hs_idle_request(shared));
  assert(hs_idle_front(shared, getpid(), 1, 42));
  assert(write(go[1], "R", 1) == 1);
  assert(read(ack[0], &token, 1) == 1 && token == 'P');
  assert(hs_idle_phase(shared) == HS_WORKER_PARKED && shared->serial == 42);
  assert(shared->device_used == UINT16_MAX && shared->consumed == shared->submitted);
  assert(!hs_idle_move(shared, HS_OPEN, HS_HANDLER));
  hs_idle_fence(shared);
  int status;
  assert(hs_exact_child(worker, 0, &status) == 1 && WIFEXITED(status) && !WEXITSTATUS(status));
  assert(!munmap(shared, sizeof *shared));
  close(go[1]);
  close(ack[0]);
  return 0;
}
