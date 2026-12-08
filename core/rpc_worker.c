#define _POSIX_C_SOURCE 200809L
#include "rpc_worker.h"
#include "exact_child.h"
#include <poll.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

struct job {
  uint64_t generation, serial;
  unsigned size;
  uint8_t request[HS_IPC_MAX];
};
struct answer { pid_t pid; int ok; pid_t reaped; int signal; };

static int io(int fd, void *data, size_t size, int writing, int idle) {
  uint8_t *p = data;
  while (size) {
    struct pollfd f = {fd, writing ? POLLOUT : POLLIN, 0};
    int ready = poll(&f, 1, idle ? -1 : 1000);
    if (ready <= 0 || !(f.revents & f.events))
      return -1;
    /* Cap each stream write to avoid blocking on the entire message. */
    size_t chunk = size > 256 ? 256 : size;
    ssize_t n = writing ? write(fd, p, chunk) : read(fd, p, chunk);
    if (n <= 0)
      return -1;
    p += n;
    size -= (size_t)n;
    idle = 0;
  }
  return 0;
}

static void worker(int fd) {
  struct job j;
  while (!io(fd, &j, sizeof j, 0, 1)) {
    struct hs_frame f;
    uint8_t reply;
    struct answer a = {.pid=getpid(), .ok=!hs_ipc_decode_request(j.request, j.size,
                        j.generation, j.serial, &f, &reply)};
    if (io(fd, &a, sizeof a, 1, 0))
      break;
  }
  _exit(0);
}

static int make_pair(int pair[2]) {
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair))
    return -1;
  if (fcntl(pair[0], F_SETFL, O_NONBLOCK) || fcntl(pair[1], F_SETFL, O_NONBLOCK)) {
    close(pair[0]);
    close(pair[1]);
    return -1;
  }
  return 0;
}

static pid_t start(int factory_fd, int *link) {
  int pair[2];
  if (make_pair(pair))
    return -1;
  pid_t p = fork();
  if (!p) {
    close(pair[0]);
    close(factory_fd);
    worker(pair[1]);
  }
  close(pair[1]);
  if (p < 0)
    close(pair[0]);
  else
    *link = pair[0];
  return p;
}

static int reap(pid_t p, int fd, int rotating) {
  int status;
  if (rotating && kill(p, SIGKILL))
    return -1;
  close(fd);
  const struct timespec pause_time = {0, 10000000};
  for (unsigned i = 0; i < 100; ++i) {
    int r = hs_exact_child(p, WNOHANG, &status);
    if (r)
      return r == 1 && (rotating ? WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL
                                : WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
    nanosleep(&pause_time, NULL);
  }
  return -1;
}

static void factory(int fd, int (*isolate)(void)) {
  if (isolate())
    _exit(1);
  int link;
  pid_t p = start(fd, &link);
  struct answer a = {.pid=p, .ok=p > 0};
  if (p <= 0)
    _exit(1);
  struct job j;
  while (!io(fd, &a, sizeof a, 1, 0) && !io(fd, &j, sizeof j, 0, 1)) {
    if (!j.size) {
      /* The only client is the owner, which issues this between RPCs. */
      if (reap(p, link, 1))
        _exit(1);
      pid_t old = p;
      p = start(fd, &link);
      if (p <= 0)
        _exit(1);
      a = (struct answer){.pid=p, .ok=p != old, .reaped=old, .signal=SIGKILL};
    } else if (io(link, &j, sizeof j, 1, 0) ||
               io(link, &a, sizeof a, 0, 0) || a.pid != p) {
      a = (struct answer){.pid=p};
      (void)io(fd, &a, sizeof a, 1, 0);
      break;
    }
  }
  _exit(reap(p, link, 0) ? 1 : 0);
}

int hs_worker_open(struct hs_worker_link *l, int (*isolate)(void)) {
  int pair[2];
  if (!isolate || make_pair(pair))
    return -1;
  pid_t p = fork();
  if (!p) {
    close(pair[0]);
    factory(pair[1], isolate);
  }
  close(pair[1]);
  if (p < 0) {
    close(pair[0]);
    return -1;
  }
  *l = (struct hs_worker_link){.fd=pair[0], .factory=p, .epoch=1};
  struct answer a;
  if (io(l->fd, &a, sizeof a, 0, 0) || !a.ok || a.pid <= 1) {
    (void)hs_worker_close(l);
    return -1;
  }
  l->worker = a.pid;
  return 0;
}

int hs_worker_validate(struct hs_worker_link *l, const uint8_t *p, size_t n,
                       uint64_t generation, uint64_t serial) {
  struct job j = {.generation=generation,.serial=serial,.size=(unsigned)n};
  struct answer a;
  if (!n || n > sizeof j.request || l->fd < 0)
    return -1;
  memcpy(j.request, p, n);
  return io(l->fd, &j, sizeof j, 1, 0) || io(l->fd, &a, sizeof a, 0, 0) ||
         a.pid != l->worker || !a.ok || a.reaped || a.signal ? -1 : 0;
}

int hs_worker_rotate(struct hs_worker_link *l) {
  struct job j = {0};
  struct answer a;
  if (l->fd < 0 || l->epoch == UINT64_MAX || io(l->fd, &j, sizeof j, 1, 0) ||
      io(l->fd, &a, sizeof a, 0, 0) || !a.ok || a.pid <= 1 || a.pid == l->worker ||
      a.reaped != l->worker || a.signal != SIGKILL)
    return -1;
  l->worker = a.pid;
  l->last_reaped = a.reaped;
  l->last_signal = a.signal;
  ++l->epoch;
  return 0;
}

int hs_worker_close(struct hs_worker_link *l) {
  if (l->fd < 0)
    return 0;
  int fd = l->fd;
  l->fd = -1;
  return reap(l->factory, fd, 0);
}
