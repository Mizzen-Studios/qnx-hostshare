#define _POSIX_C_SOURCE 200809L
#include "host_supervisor.h"
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { NORMAL, WRONG_PEER, BAD_VERSION, FAIL_ATTACH, STALE, OVERSIZE };
struct fixture {
  struct hs_host_supervisor s;
  struct hs_host_proof proof;
  unsigned probes, attaches;
  int mode;
};
struct handshake { uint64_t generation, op; };

static int probe(void *ctx, struct hs_host_proof *out) {
  struct fixture *f = ctx;
  assert(f->s.phase == HS_HOST_STAGING && f->s.child == 0 && f->s.fd == -1);
  ++f->probes;
  *out = f->proof;
  return 0;
}

static int worker(int fd, void *dma, size_t length, uint64_t gen, void *ctx) {
  struct fixture *f = ctx;
  assert(dma == f->s.dma && length == f->s.extent.length);
  unsigned char *p = dma;
  assert(*p == gen - 1);
  *p = (unsigned char)gen;

  for (uint64_t op = 1; op <= 2; ++op) {
    struct handshake msg;
    assert(hs_host_receive(fd, f->s.owner, getuid(), getgid(), &msg, sizeof msg) == 0);
    assert(msg.generation == gen && msg.op == op);
    if (f->mode == WRONG_PEER) {
      /* The same inherited endpoint and UID/GID are not enough. */
      pid_t other = fork();
      assert(other >= 0);
      if (other == 0)
        _exit(send(fd, &msg, sizeof msg, 0) == sizeof msg ? 0 : 1);
      int st;
      assert(waitpid(other, &st, 0) == other && st == 0);
      break;
    }
    if ((f->mode == BAD_VERSION && op == 1) || (f->mode == FAIL_ATTACH && op == 2))
      msg.op = 0;
    if (f->mode == STALE)
      --msg.generation;
    struct handshake packets[] = {msg, msg};
    size_t size = f->mode == OVERSIZE ? sizeof packets : sizeof msg;
    assert(send(fd, packets, size, 0) == (ssize_t)size);
    if (!msg.op || f->mode == OVERSIZE || f->mode == STALE)
      break;
  }
  char unused;
  assert(recv(fd, &unused, 1, 0) <= 0);
  /* Keep a live worker idle until the supervisor/test explicitly stops it.
   * The socket timeout is to bound handshakes, not worker lifetime. */
  if (f->mode == NORMAL)
    for (;;) pause();
  return 0;
}

static int attach(int fd, pid_t worker_pid, uint64_t gen, void *ctx) {
  struct fixture *f = ctx;
  assert(f->s.phase == HS_HOST_STAGING && f->s.generation + 1 == gen);
  assert(f->s.child == worker_pid && f->s.fd == fd);
  ++f->attaches;
  for (uint64_t op = 1; op <= 2; ++op) {
    struct handshake msg = {gen, op};
    if (send(fd, &msg, sizeof msg, 0) != sizeof msg ||
        hs_host_receive(fd, worker_pid, getuid(), getgid(), &msg, sizeof msg) ||
        msg.generation != gen || msg.op != op)
      return -1;
  }
  return 0;
}

static void init(struct fixture *f) {
  *f = (struct fixture){0};
  assert(hs_host_init(&f->s, 4096, 71) == 0);
  f->proof = (struct hs_host_proof){f->s.extent, HS_HOST_ALL};
}

static void await_reap(struct hs_host_supervisor *s) {
  const struct timespec delay = {.tv_nsec = 1000000};
  int r = 0;
  for (int i = 0; i < 1000 && !r; ++i) {
    r = hs_host_reap(s);
    if (!r) nanosleep(&delay, NULL);
  }
  assert(r == 1 && s->child == 0 && s->fd == -1);
}

static void stop_and_reap(struct hs_host_supervisor *s) {
  assert(s->child > 0 && kill(s->child, SIGKILL) == 0);
  await_reap(s);
}

static void replacement(void) {
  struct fixture f;
  init(&f);
  void *mapping = f.s.dma;
  assert(hs_host_stage(&f.s, probe, worker, attach, &f) == 0);
  assert(f.s.generation == 1 && f.s.phase == HS_HOST_LIVE);
  pid_t frontend = fork();
  assert(frontend >= 0);
  if (frontend == 0) {
    close(f.s.fd);
    /* Independent process cannot reap the supervisor's worker. */
    _exit(hs_host_reap(&f.s) == -1 ? 0 : 1);
  }
  /* An unrelated exited child remains waitable by its own PID. */
  assert(hs_host_reap(&f.s) == 0);
  int st;
  assert(waitpid(frontend, &st, 0) == frontend && st == 0);
  assert(hs_host_stage(&f.s, probe, worker, attach, &f) == -1);
  pid_t first = f.s.child;
  stop_and_reap(&f.s);
  assert(f.s.phase == HS_HOST_REAPED && *(unsigned char *)mapping == 1);
  assert(hs_host_stage(&f.s, probe, worker, attach, &f) == 0);
  assert(f.s.child != first && f.s.dma == mapping && *(unsigned char *)mapping == 2);
  assert(f.s.generation == 2 && f.s.phase == HS_HOST_LIVE);
  assert(f.probes == 2 && f.attaches == 2);
  stop_and_reap(&f.s);
}

static void missing_proof(unsigned which) {
  struct fixture f;
  init(&f);
  assert(hs_host_stage(&f.s, probe, worker, attach, &f) == 0);
  stop_and_reap(&f.s);
  if (which < 5) f.proof.checks &= ~(1u << which);
  if (which == 5) ++f.proof.extent.pci_identity;
  if (which == 6) ++f.proof.extent.dma_identity;
  if (which == 7) --f.proof.extent.length;
  assert(hs_host_stage(&f.s, probe, worker, attach, &f) == -1);
  assert(f.s.phase == HS_HOST_FENCED && f.s.child == 0 && f.s.fd == -1);
  assert(f.s.generation == 1 && *(unsigned char *)f.s.dma == 1 && f.attaches == 1);
  f.proof = (struct hs_host_proof){f.s.extent, HS_HOST_ALL};
  assert(hs_host_stage(&f.s, probe, worker, attach, &f) == -1 && f.probes == 2);
}

static void rejected_attach(int mode) {
  struct fixture f;
  init(&f);
  assert(hs_host_stage(&f.s, probe, worker, attach, &f) == 0);
  stop_and_reap(&f.s);
  f.mode = mode;
  assert(hs_host_stage(&f.s, probe, worker, attach, &f) == -1);
  assert(f.s.phase == HS_HOST_FENCED && f.s.fd == -1 && f.s.generation == 1);
  await_reap(&f.s);
  assert(f.s.phase == HS_HOST_FENCED && *(unsigned char *)f.s.dma == 2);
  assert(hs_host_stage(&f.s, probe, worker, attach, &f) == -1 && f.probes == 2);
}

static void lost_reap(void) {
  struct fixture f;
  init(&f);
  assert(hs_host_stage(&f.s, probe, worker, attach, &f) == 0);
  /* Deliberately violate sole-waiter ownership. ECHILD must never recover. */
  const pid_t pid = f.s.child;
  assert(kill(pid, SIGKILL) == 0 && waitpid(pid, NULL, 0) == pid);
  assert(hs_host_reap(&f.s) == -1 && f.s.phase == HS_HOST_FENCED && f.s.child == 0);
  assert(f.s.fd == -1 && *(unsigned char *)f.s.dma == 1);
  assert(hs_host_stage(&f.s, probe, worker, attach, &f) == -1 && f.probes == 1);
}

int main(void) {
  alarm(15);
  replacement();
  for (unsigned i = 0; i < 8; ++i) missing_proof(i);
  for (int mode = WRONG_PEER; mode <= OVERSIZE; ++mode) rejected_attach(mode);
  lost_reap();
  puts("Linux host supervisor: exact reap, pinned ownership, peer/generation and fail-closed gates passed");
}
