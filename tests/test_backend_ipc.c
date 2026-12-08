#define _POSIX_C_SOURCE 200809L
#include "backend_ipc.h"
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#define CORPUS (1024u * 1024u)
static uint8_t corpus[CORPUS], output[CORPUS];

static uint64_t le(const uint8_t *p, unsigned n) {
  uint64_t v = 0;
  for (unsigned i = 0; i < n; ++i)
    v |= (uint64_t)p[i] << (8 * i);
  return v;
}

static void worker(int fd, uint64_t generation, int wrong_object) {
  uint8_t request[HS_IPC_MAX], reply[HS_IPC_MAX], body[HS_IPC_DATA + 4];
  struct hs_backend_peer peer = {generation, 0, 0};
  for (;;) {
    struct hs_frame f;
    uint8_t kind;
    size_t r;
    ssize_t n = recv(fd, request, sizeof request, MSG_TRUNC);
    if (n == 0)
      _exit(0);
    assert(n > 0);
    assert(!hs_backend_accept(&peer, request, (size_t)n, &f, &kind));
    if (f.kind != 116) {
      size_t len;
      memset(body, 0, 28);
      switch (f.kind) {
      case 100:
        memcpy(body, f.body, f.body_length);
        len = f.body_length;
        break;
      case 104:
        len = 13;
        break;
      case 110:
        assert(le(f.body, 4) == 1 && le(f.body + 4, 4) == generation + 1);
        assert(f.body_length == 23 && !memcmp(f.body + 8, "\2\0\3\0sub\6\0corpus", 15));
        body[0] = 2;
        body[20] = wrong_object ? 98 : 99;
        len = 28;
        break;
      case 12:
        assert(le(f.body, 4) == generation + 1);
        body[5] = wrong_object ? 98 : 99;
        len = 17;
        break;
      default:
        abort();
      }
      assert(!hs_ipc_reply(reply, &r, generation, peer.serial, kind, f.tag, body, len));
      assert(send(fd, reply, r, 0) == (ssize_t)r);
      continue;
    }
    assert(f.kind == 116 && le(f.body, 4) == generation + 1);
    uint64_t offset = le(f.body + 4, 8);
    size_t count = (size_t)le(f.body + 12, 4);
    assert(offset <= CORPUS && count <= CORPUS - offset);
    /* Test-only staged-work marker, not evidence of native DMA. */
    assert(send(fd, "I", 1, 0) == 1);
    char go;
    if (recv(fd, &go, 1, 0) != 1)
      _exit(1);
    assert(go == 'G');
    for (unsigned i = 0; i < 4; ++i)
      body[i] = (uint8_t)(count >> (8 * i));
    memcpy(body + 4, corpus + offset, count);
    assert(!hs_ipc_reply(reply, &r, generation, peer.serial, kind, f.tag, body, count + 4));
    assert(send(fd, reply, r, 0) == (ssize_t)r);
  }
}

struct fixture {
  int fd, kill_read, no_proof, uncertain, corrupt, wrong_object, calls, restarts;
  int reaped, quiesced, attaches, idle_dead, attach_fail, fail_serial;
  struct hs_frontend *front;
  pid_t pid;
  uint64_t generation;
};

static void start(struct fixture *x, uint64_t generation) {
  int pair[2];
  const struct timeval timeout = {3, 0};
  assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair));
  for (unsigned i = 0; i < 2; ++i)
    assert(!setsockopt(pair[i], SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout));
  x->pid = fork();
  assert(x->pid >= 0);
  if (!x->pid) {
    close(pair[0]);
    worker(pair[1], generation, x->wrong_object);
    _exit(2);
  }
  close(pair[1]);
  x->fd = pair[0];
  x->generation = generation;
}

static enum hs_ipc_result observe(struct fixture *x, int flags) {
  int status;
  pid_t p;
  do {
    p = waitpid(x->pid, &status, flags);
  } while (p < 0 && errno == EINTR);
  if (!p)
    return HS_IPC_OK;
  if (p != x->pid || (!WIFSIGNALED(status) && !WIFEXITED(status)))
    return HS_IPC_UNCERTAIN;
  close(x->fd);
  x->fd = -1;
  x->reaped = 1;
  return HS_IPC_DEAD;
}

static enum hs_ipc_result probe(void *ctx, uint64_t generation) {
  struct fixture *x = ctx;
  assert(generation == x->generation);
  return observe(x, x->idle_dead ? 0 : WNOHANG);
}

static enum hs_ipc_result call(void *ctx, const uint8_t *req, size_t n, uint8_t *reply, size_t *r) {
  struct fixture *x = ctx;
  char marker;
  ++x->calls;
  if (x->uncertain)
    return HS_IPC_UNCERTAIN;
  assert(send(x->fd, req, n, 0) == (ssize_t)n);
  assert(recv(x->fd, &marker, 1, 0) == 1 && marker == 'I');
  if (x->kill_read) {
    --x->kill_read;
    assert(!kill(x->pid, SIGKILL));
    return observe(x, 0);
  }
  assert(send(x->fd, "G", 1, 0) == 1);
  ssize_t got = recv(x->fd, reply, *r, MSG_TRUNC);
  assert(got > (ssize_t)HS_IPC_HEADER && (size_t)got <= *r);
  *r = (size_t)got;
  if (x->corrupt == 1)
    --reply[0];              /* stale generation */
  if (x->corrupt == 2)
    --reply[8];              /* stale serial */
  if (x->corrupt == 3)
    reply[HS_IPC_HEADER+5] ^= 1; /* stale 9P tag */
  return HS_IPC_OK;
}

static int quiesce(void *ctx, uint64_t old) {
  struct fixture *x = ctx;
  assert(x->fd == -1 && x->generation == old && x->reaped && !x->quiesced);
  ++x->restarts;
  if (x->no_proof)
    return EIO;
  x->quiesced = 1; /* Synthetic: this fixture has no DMA, PCI or IRQs. */
  return 0;
}

static int attach(void *ctx, uint64_t next, uint64_t *serial) {
  struct fixture *x = ctx;
  assert(x->quiesced && x->reaped && next == x->generation + 1);
  x->quiesced = x->reaped = x->idle_dead = 0;
  ++x->attaches;
  start(x, next);
  uint8_t req[HS_IPC_MAX], reply[HS_IPC_MAX];
  const uint8_t ver[] = {0, 16, 0, 0, 8, 0, '9','P','2','0','0','0','.','L'};
  const uint8_t att[] = {1, 0, 0, 0, 255, 255, 255, 255, 4, 0, 'r','o','o','t',0,0,0,0,0,0};
  struct hs_frame f;
  for (unsigned i = 0; i < 2; ++i) {
    size_t n;
    unsigned kind = i ? 104 : 100, tag = i ? 1 : HS_NOTAG;
    assert(!hs_ipc_request(req, &n, next, i+1, kind, tag,
                           i ? att : ver, i ? sizeof att : sizeof ver));
    assert(send(x->fd, req, n, 0) == (ssize_t)n);
    ssize_t r = recv(x->fd, reply, sizeof reply, MSG_TRUNC);
    assert(r > 0 && !hs_ipc_decode_reply(reply, (size_t)r, next, i+1, kind+1, tag, &f));
    assert(f.kind == kind+1);
    if (!i)
      assert(f.body_length == sizeof ver && !memcmp(f.body, ver, sizeof ver));
    if (!i && x->attach_fail)
      return EIO; /* VERSION alone must not publish this generation. */
  }
  *serial = x->fail_serial ? 1 : 2;
  return 0;
}

static int reopen(void *ctx, const char *path, uint32_t *fid, uint64_t *qid) {
  struct fixture *x = ctx;
  assert(!strcmp(path, "sub/corpus"));
  *fid = (uint32_t)x->generation + 1;
  uint8_t walk[] = {1,0,0,0,0,0,0,0,2,0,3,0,'s','u','b',6,0,'c','o','r','p','u','s'};
  uint8_t open[8] = {0};
  walk[4] = open[0] = (uint8_t)*fid;
  struct hs_frame f;
  uint8_t req[HS_IPC_MAX], reply[HS_IPC_MAX];
  for (unsigned i = 0; i < 2; ++i) {
    size_t n;
    unsigned kind = i ? 12 : 110;
    uint64_t serial = ++x->front->serial;
    assert(!hs_ipc_request(req, &n, x->generation, serial, kind, 9,
                           i ? open : walk, i ? sizeof open : sizeof walk));
    assert(send(x->fd, req, n, 0) == (ssize_t)n);
    ssize_t r = recv(x->fd, reply, sizeof reply, MSG_TRUNC);
    assert(r > 0 && !hs_ipc_decode_reply(reply, (size_t)r, x->generation, serial, kind+1, 9, &f));
    assert(f.kind == kind+1);
    if (!i)
      assert(f.body[0] == 2 && f.body[1] == 0);
  }
  *qid = le(f.body + 5, 8);
  return 0;
}

static void stop(struct fixture *x) {
  if (x->fd < 0)
    return;
  int status;
  close(x->fd);
  assert(waitpid(x->pid, &status, 0) == x->pid && WIFEXITED(status) && !WEXITSTATUS(status));
}

int main(void) {
  static const struct hs_backend_ops ops = {
    .call = call, .probe = probe, .quiesce = quiesce, .attach = attach,
    .replay_inflight = 1, .reopen = reopen,
  };
  struct hs_backend_ops idle_only = ops;
  idle_only.replay_inflight = 0;
  uint8_t req[HS_IPC_MAX], body[16] = {1, 0, 0, 0, 1};
  size_t n;
  struct hs_frame f;
  uint8_t kind;
  assert(!hs_ipc_request(req, &n, 1, 1, 116, 1, body, sizeof body));
  assert(!hs_ipc_decode_request(req, n, 1, 1, &f, &kind) && kind == 117);
  for (size_t i = 0; i < n; ++i)
    assert(hs_ipc_decode_request(req, i, 1, 1, &f, &kind));
  assert(hs_ipc_decode_request(req, n + 1, 1, 1, &f, &kind));
  assert(hs_ipc_decode_request(req, n, 1, 2, &f, &kind));
  struct hs_backend_peer peer = {1, 0, 0};
  assert(!hs_backend_accept(&peer, req, n, &f, &kind));
  assert(hs_backend_accept(&peer, req, n, &f, &kind)); /* same request twice */
  assert(peer.fenced && peer.serial == 1);
  assert(!hs_ipc_request(req, &n, 1, 2, 116, 2, body, sizeof body));
  assert(hs_backend_accept(&peer, req, n, &f, &kind)); /* cannot un-fence */
  assert(hs_ipc_request(req, &n, 1, 1, 12, 1, body, 8));
  assert(hs_ipc_request(req, &n, 1, 1, 118, 1, body, sizeof body));
  body[13] = 16;
  assert(hs_ipc_request(req, &n, 1, 1, 116, 1, body, sizeof body));

  for (size_t i = 0; i < CORPUS; ++i)
    corpus[i] = (uint8_t)((i * 391u) ^ (i >> 7) ^ (i >> 16));
  struct fixture x = {0};
  struct hs_frontend front = {&ops, &x, 1, 0, 0};
  struct hs_read_handle h = {"sub/corpus", 1, 99, 0, 2};
  x.front = &front;
  start(&x, 1);
  for (size_t at = 0; at < CORPUS; ) {
    size_t count = CORPUS - at < HS_IPC_DATA ? CORPUS - at : HS_IPC_DATA;
    if ((at / (HS_IPC_DATA)) % 12 == 0 && x.restarts < 20)
      x.kill_read = 1;
    assert(!hs_backend_read(&front, &h, output + at, count, &n));
    assert(n == count);
    at += n;
    assert(h.offset == at);
  }
  assert(x.restarts == 20 && front.generation == 21 && !memcmp(corpus, output, CORPUS));
  stop(&x);

  for (int scenario = 0; scenario < 6; ++scenario) {
    x = (struct fixture){0};
    front = (struct hs_frontend){&ops, &x, 1, 0, 0};
    h = (struct hs_read_handle){"sub/corpus", 1, 99, 20, 2};
    x.front = &front;
    start(&x, 1);
    x.no_proof = x.kill_read = scenario == 0;
    x.uncertain = scenario == 1;
    if (scenario >= 2 && scenario <= 4)
      x.corrupt = scenario - 1;
    if (scenario == 5)
      x.wrong_object = x.kill_read = 1;
    uint8_t byte = 37;
    assert(hs_backend_read(&front, &h, &byte, 1, &n) == (scenario == 5 ? ESTALE : EIO));
    assert(!n && byte == 37 && h.offset == 20 && front.fenced && x.calls == 1);
    assert(hs_backend_read(&front, &h, &byte, 1, &n) == EIO && x.calls == 1);
    stop(&x);
  }
  for (int scenario = 0; scenario < 7; ++scenario) {
    x = (struct fixture){0};
    front = (struct hs_frontend){scenario < 2 ? &idle_only : &ops, &x, 1, 0, 0};
    h = (struct hs_read_handle){"sub/corpus", 1, 99, 20, 2};
    x.front = &front;
    start(&x, 1);
    if (scenario == 0 || scenario == 6) {
      x.idle_dead = 1;
      assert(!kill(x.pid, SIGKILL));
    } else {
      x.kill_read = scenario == 5 ? 2 : 1;
    }
    x.attach_fail = scenario == 2;
    x.fail_serial = scenario == 3;
    if (scenario == 4)
      front.generation = x.generation = UINT64_MAX, h.generation = UINT64_MAX;
    uint8_t byte = 37;
    if (scenario == 4) {
      /* Force a reaped death before any wire traffic on exhausted generation. */
      x.idle_dead = 1;
      assert(!kill(x.pid, SIGKILL));
    }
    if (scenario == 6)
      x.kill_read = 1; /* second death on the first send after idle recovery */
    if (scenario == 0) {
      assert(!hs_backend_read(&front, &h, &byte, 1, &n));
      assert(n == 1 && byte == corpus[20] && h.offset == 21 && h.generation == 2);
      assert(front.serial == 5 && x.calls == 1 && x.attaches == 1);
    } else {
      assert(hs_backend_read(&front, &h, &byte, 1, &n) == EIO);
      assert(!n && byte == 37 && h.offset == 20 && front.fenced);
      assert(x.restarts == (scenario == 1 || scenario == 4 ? 0 : 1));
      assert(front.generation == (scenario == 4 ? UINT64_MAX : scenario >= 5 ? 2 : 1));
      assert(x.calls == (scenario == 4 ? 0 : scenario == 5 ? 2 : 1));
    }
    stop(&x);
  }
  puts("1 MiB byte-exact across 20 host worker kills; uncertain and stale replies fenced");
}
