/* Experimental QNX-only split mount. No automatic respawn or DMA replay. */
#include <sys/wait.h>
#include "backend_ipc.h"

struct split_link {
  int channel, coid, shutdown_rcvid;
  pid_t frontend, backend;
  int loss_logged;
  struct hs_frontend state;
  uint8_t reply[HS_IPC_MAX];
};
static struct split_link split = {.channel = -1, .coid = -1, .shutdown_rcvid = -1};

/* R1 checks its backend parent; the barrier frontend checks its custody
 * parent. The barrier also fences its fixed coid on worker loss. */
static int split_backend_present(void) {
  return split.backend > 0 && getppid() == (split_idle ? split_owner : split.backend);
}

static int split_send(const void *request, size_t size, void *reply, size_t capacity) {
  if (split_idle) {
    int phase = hs_idle_phase(split_idle);
    if (phase != HS_WARMUP && phase != HS_HANDLER && phase != HS_DRAIN_HANDLER) {
      errno = EIO;
      return -1;
    }
  }
  if (!split_backend_present()) {
    errno = ESRCH;
    return -1;
  }
  uint64_t timeout = UINT64_C(5000000000);
  if (TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &timeout, NULL) < 0)
    return -1;
  return MsgSend(split.coid, request, size, reply, capacity);
}

static enum hs_ipc_result split_call(void *ctx, const uint8_t *request, size_t size,
                                    uint8_t *reply, size_t *capacity) {
  (void)ctx;
  int n = split_send(request, size, reply, *capacity);
  if (n <= 0 || (size_t)n > *capacity) {
    int error = n < 0 ? errno : EPROTO;
    if (!split.loss_logged) {
      split.loss_logged = 1;
      printf("HOSTSHARE SPLIT_LINK_FENCED backend=%ld generation=%llu parent_changed=%d errno=%d\n",
             (long)split.backend, (unsigned long long)split.state.generation,
             !split_backend_present(), error);
    }
    return HS_IPC_UNCERTAIN; /* Only a supervisor's reap could authorize recovery. */
  }
  *capacity = (size_t)n;
  return HS_IPC_OK;
}

static int split_rpc(uint8_t kind, uint16_t tag, const void *body, size_t size,
                     uint8_t reply_kind, struct hs_frame *frame) {
  struct hs_frontend *front = &split.state;
  uint8_t request[HS_IPC_MAX];
  size_t n, r = sizeof split.reply;
  if (front->fenced || front->serial == UINT64_MAX)
    return EIO;
  uint64_t serial = front->serial + 1;
  if (hs_ipc_request(request, &n, front->generation, serial, kind, tag, body, size))
    return EINVAL;
  front->serial = serial;
  if (split_call(NULL, request, n, split.reply, &r) != HS_IPC_OK ||
      hs_ipc_decode_reply(split.reply, r, front->generation, serial, reply_kind, tag, frame)) {
    front->fenced = 1;
    return EIO;
  }
  return frame->kind == 7 ? hs_9p_errno(get32(frame->body)) : 0;
}

static int split_backend_loop(struct adapter *a) {
  struct hs_backend_peer peer = {1, 0, 0};
  uint8_t request[HS_IPC_MAX], reply[HS_IPC_MAX];
  for (;;) {
    if (!split_idle) {
      int status;
      pid_t exited = waitpid(split.frontend, &status, WNOHANG);
      if (exited == split.frontend) {
        split.frontend = 0;
        return 1; /* frontend did not request a normal detach */
      }
      if (exited < 0 && errno != EINTR)
        return 1;
    }
    if (split_idle) {
      if (hs_lifeline_check(split_lifeline[0]) != HS_LIFE_OPEN)
        return 1;
      int phase = hs_idle_phase(split_idle);
      if (phase == HS_FRONT_IDLE) {
        __sync_synchronize();
        uint16_t available = r16(a->dma + 130), used = r16(a->dma + 4098);
        __sync_synchronize();
        hs_idle_worker(split_idle, getpid(), !peer.fenced, peer.generation, peer.serial,
                       a->avail, available, used, a->used);
        /* No more receives/submissions, including on bad evidence. */
      }
      if (phase == HS_FRONT_IDLE || phase == HS_FENCED || phase == HS_WORKER_PARKED) {
        /* TERM of the frontend closes its lifeline only after mount exit.
         * The still-owning worker can run its existing cleanup; neither
         * its cleanup nor its exit authorizes the supervisor to release DMA. */
        while (hs_lifeline_check(split_lifeline[0]) == HS_LIFE_OPEN)
          poll(NULL, 0, 100);
        return 1;
      }
    }
    if (rpc_worker.fd >= 0) {
      const struct timespec zero = {0, 0};
      int sig = sigtimedwait(&worker_rotate_signals, NULL, &zero);
      if (sig == SIGUSR1) {
        __sync_synchronize();
        uint16_t avail = r16(a->dma + 130), used = r16(a->dma + 4098);
        pid_t old = rpc_worker.worker;
        if (peer.fenced || a->avail != avail || a->used != used || avail != used ||
            hs_worker_rotate(&rpc_worker)) {
          peer.fenced = 1;
          puts("HOSTSHARE R2 FENCED");
        } else {
          printf("HOSTSHARE R2 scope=%s owner=%ld old=%ld worker=%ld epoch=%llu generation=%llu serial=%llu factory=%ld reaped=%ld signal=%d submitted=%u avail=%u used=%u consumed=%u\n",
                 HS_R2_SCOPE, (long)getpid(), (long)old, (long)rpc_worker.worker,
                 (unsigned long long)rpc_worker.epoch, (unsigned long long)peer.generation,
                 (unsigned long long)peer.serial, (long)rpc_worker.factory,
                 (long)rpc_worker.last_reaped, rpc_worker.last_signal,
                 (unsigned)a->avail, (unsigned)avail, (unsigned)used, (unsigned)a->used);
        }
      } else if (errno != EAGAIN && errno != EINTR) {
        peer.fenced = 1;
      }
    }
    uint64_t timeout = UINT64_C(200000000);
    if (TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, NULL, &timeout, NULL) < 0)
      return 1;
    struct _msg_info info = {0};
    rcvid_t id = MsgReceive(split.channel, request, sizeof request, &info);
    if (id < 0) {
      if (errno == ETIMEDOUT || errno == EINTR)
        continue;
      return 1;
    }
    if (!id)
      continue;
    if (info.nd != 0 || info.pid != split.frontend ||
        (split_idle && hs_lifeline_check(split_lifeline[0]) != HS_LIFE_OPEN)) {
      MsgError(id, EPERM);
      continue;
    }
    if (split_idle) {
      int phase = hs_idle_phase(split_idle);
      if (phase != HS_WARMUP && phase != HS_HANDLER && phase != HS_DRAIN_HANDLER) {
        hs_idle_fence(split_idle);
        MsgError(id, EIO);
        continue;
      }
    }
    if (!split_idle && info.srcmsglen == 1 && info.msglen == 1 && request[0] == 0) {
      split.shutdown_rcvid = id;
      return peer.fenced ? 1 : 0;
    }
    struct hs_frame f, result;
    uint8_t reply_kind;
    size_t n;
    if (info.msglen != info.srcmsglen ||
        hs_backend_accept(&peer, request, (size_t)info.msglen, &f, &reply_kind)) {
      MsgError(id, EIO);
      continue;
    }
    if (rpc_worker.fd >= 0 &&
        hs_worker_validate(&rpc_worker, request, (size_t)info.msglen, peer.generation, peer.serial)) {
      peer.fenced = 1;
      MsgError(id, EIO);
      continue;
    }
    a->ipc_serial = peer.serial;
    int e = exchange(a, f.kind, f.tag, f.body, f.body_length, reply_kind, &result);
    if ((e && !a->remote_error) ||
        hs_ipc_reply(reply, &n, peer.generation, peer.serial, result.kind, result.tag,
                     result.body, result.body_length)) {
      peer.fenced = 1;
      MsgError(id, EIO);
      continue;
    }
    if (MsgReply(id, (int)n, reply, n) < 0)
      peer.fenced = 1;
  }
}
