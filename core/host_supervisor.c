#define _GNU_SOURCE
#include "host_supervisor.h"
#include <errno.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

struct control { uint64_t generation, kind; };
enum { GO = 1, READY = 2 };

int hs_host_init(struct hs_host_supervisor *s, size_t size, uint64_t pci) {
  if (!size || !pci)
    return -1;
  void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  if (p == MAP_FAILED)
    return -1;
  if (mlock(p, size) < 0) {
    munmap(p, size); /* No worker or device has seen it. */
    return -1;
  }
  *s = (struct hs_host_supervisor){
    .dma = p, .extent = {pci, (uintptr_t)p, size}, .owner = getpid(),
    .uid = getuid(), .gid = getgid(), .fd = -1
  };
  return 0;
}

static void close_link(struct hs_host_supervisor *s) {
  if (s->fd >= 0) {
    close(s->fd);
    s->fd = -1;
  }
}

int hs_host_reap(struct hs_host_supervisor *s) {
  if (getpid() != s->owner || s->child <= 0)
    return -1;
  int status;
  pid_t got;
  do {
    got = waitpid(s->child, &status, WNOHANG);
  } while (got < 0 && errno == EINTR);
  if (got == 0)
    return 0;
  if (got != s->child || (!WIFEXITED(status) && !WIFSIGNALED(status))) {
    if (got < 0 && errno == ECHILD)
      s->child = 0; /* Ownership lost; never wait on a recycled PID. */
    close_link(s);
    s->phase = HS_HOST_FENCED;
    return -1;
  }
  close_link(s);
  s->child = 0;
  s->phase = s->phase == HS_HOST_LIVE ? HS_HOST_REAPED : HS_HOST_FENCED;
  return 1;
}

int hs_host_receive(int fd, pid_t pid, uid_t uid, gid_t gid, void *packet, size_t size) {
  struct iovec iov = {packet, size};
  union {
    struct cmsghdr align;
    char data[CMSG_SPACE(sizeof(struct ucred))];
  } ancillary;
  struct msghdr msg = {
    .msg_iov = &iov, .msg_iovlen = 1,
    .msg_control = ancillary.data, .msg_controllen = sizeof ancillary.data
  };
  ssize_t n = recvmsg(fd, &msg, MSG_CMSG_CLOEXEC);
  if (n < 0)
    return -1;
  int authentic = 0, unexpected = 0;
  for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
    if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_CREDENTIALS &&
        c->cmsg_len == CMSG_LEN(sizeof(struct ucred)) && !authentic) {
      struct ucred cred;
      memcpy(&cred, CMSG_DATA(c), sizeof cred);
      authentic = cred.pid == pid && cred.uid == uid && cred.gid == gid;
      unexpected |= !authentic;
    } else {
      unexpected = 1;
      /* Close every received fd even when ancillary data was truncated. */
      if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS)
        for (size_t i = 0; i < (c->cmsg_len - CMSG_LEN(0)) / sizeof(int); ++i) {
          int passed;
          memcpy(&passed, CMSG_DATA(c) + i * sizeof(int), sizeof passed);
          close(passed);
        }
    }
  }
  return (size_t)n == size && n > 0 && !(msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) &&
         authentic && !unexpected ? 0 : -1;
}

static int receive(int fd, pid_t pid, uid_t uid, gid_t gid, struct control expected) {
  struct control packet;
  return hs_host_receive(fd, pid, uid, gid, &packet, sizeof packet) ||
         packet.generation != expected.generation || packet.kind != expected.kind;

}

static int transmit(int fd, struct control packet) {
  return send(fd, &packet, sizeof packet, MSG_NOSIGNAL) == sizeof packet ? 0 : -1;
}

int hs_host_stage(struct hs_host_supervisor *s, hs_host_probe_fn probe,
                  hs_host_worker_fn worker, hs_host_attach_fn attach, void *ctx) {
  if (getpid() != s->owner || s->child ||
      (s->phase != HS_HOST_NEW && s->phase != HS_HOST_REAPED))
    return -1;

  s->phase = HS_HOST_STAGING;
  struct hs_host_proof proof = {0};
  if (!probe || !worker || !attach || s->generation == UINT64_MAX ||
      probe(ctx, &proof) || proof.checks != HS_HOST_ALL ||
      proof.extent.pci_identity != s->extent.pci_identity ||
      proof.extent.dma_identity != s->extent.dma_identity ||
      proof.extent.length != s->extent.length)
    goto fail;

  int fd[2];
  if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fd) < 0)
    goto fail;
  for (size_t i = 0; i < 2; ++i) {
    const int on = 1;
    const struct timeval timeout = {.tv_sec = 2};
    if (setsockopt(fd[i], SOL_SOCKET, SO_PASSCRED, &on, sizeof on) ||
        setsockopt(fd[i], SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout) ||
        setsockopt(fd[i], SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout))
      goto close_pair;
  }

  uint64_t next = s->generation + 1;
  pid_t pid = fork();
  if (pid < 0)
    goto close_pair;
  if (pid == 0) {
    close(fd[0]);
    if (receive(fd[1], s->owner, s->uid, s->gid, (struct control){next, GO}) ||
        transmit(fd[1], (struct control){next, READY}))
      _exit(1);
    _exit(worker(fd[1], s->dma, s->extent.length, next, ctx) ? 1 : 0);
  }
  close(fd[1]);
  s->child = pid;
  s->fd = fd[0];
  if (transmit(s->fd, (struct control){next, GO}) ||
      receive(s->fd, pid, s->uid, s->gid, (struct control){next, READY}) ||
      attach(s->fd, pid, next, ctx) || hs_host_reap(s) != 0)
    goto fail;
  s->generation = next;
  s->phase = HS_HOST_LIVE;
  return 0;

close_pair:
  close(fd[0]);
  close(fd[1]);
fail:
  close_link(s);
  s->phase = HS_HOST_FENCED;
  return -1;
}
