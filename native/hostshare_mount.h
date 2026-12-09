/* Original bounded read-only QNX resource manager; included after adapter RPC. */
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <dirent.h>
#include <fcntl.h>
#include <stddef.h>
#include <signal.h>
#include <grp.h>
#include <sys/procmgr.h>
#include "change_watch.h"
#include "getattr_layout.h"
static uint64_t get64(const uint8_t *p) { return get32(p) | ((uint64_t)get32(p + 4) << 32); }
static void put64(uint8_t *p, uint64_t n) {
  le32(p, n);
  le32(p + 4, n >> 32);
}
struct mount_attr {
  iofunc_attr_t base;
  uint32_t fid;
  struct hs_read_handle replay;
  iofunc_notify_t notify[3];
  struct hs_watch watch;
  int watch_config;
};
static struct adapter *mount_adapter;
static int mount_watch_config;
static struct mount_attr *config_watch; /* Only one watching open; reload uses another FD. */
/* Diagnostic scheduling window, disabled normally; no DMA submitted during pause. */
static int mount_pause_read;
static uint32_t next_fid = 2;
static uint16_t next_tag = 1;
static uint8_t mount_reply[8192];
static int rpc(uint8_t type, const void *body, size_t n, uint8_t reply, struct hs_frame *f) {
  uint16_t tag = next_tag++;
  if (next_tag == HS_NOTAG)
    next_tag = 1;
  return mount_adapter ? exchange(mount_adapter, type, tag, body, n, reply, f)
                       : split_rpc(type, tag, body, n, reply, f);
}
static void clunk(uint32_t fid) {
  uint8_t b[4];
  struct hs_frame f;
  le32(b, fid);
  (void)rpc(120, b, 4, 121, &f);
}
/* Transfer ownership of one intermediate fid at a time. */
static int walk_path(const char *path, uint32_t *result) {
  uint32_t parent = 1;
  do {
    uint8_t b[4089] = {0};
    struct hs_frame f;
    size_t at = 10;
    unsigned count = 0;
    int e = EOK;
    uint32_t fid = next_fid;
    if (fid == HS_NOFID) {
      if (parent != 1)
        clunk(parent);
      return EMFILE;
    }
    next_fid++;
    le32(b, parent);
    le32(b + 4, fid);
    while (*path && count < 16) {
      const char *end = strchr(path, '/');
      size_t n = end ? (size_t)(end - path) : strlen(path);
      if (n > 255) {
        e = ENAMETOOLONG;
        break;
      }
      if (!n || (n == 1 && path[0] == '.') || (n == 2 && path[0] == '.' && path[1] == '.')) {
        e = EINVAL;
        break;
      }
      if (sizeof b - at < 2 + n)
        break;
      b[at] = n;
      b[at + 1] = n >> 8;
      memcpy(b + at + 2, path, n);
      at += 2 + n;
      count++;
      path += n;
      if (*path)
        path++;
    }
    b[8] = count;
    if (!e)
      e = rpc(110, b, at, 111, &f);
    if (!e && (f.body[0] != count || f.body[1])) {
      if (f.body[0] || f.body[1])
        clunk(fid);
      e = ENOENT;
    }
    if (parent != 1)
      clunk(parent);
    if (e)
      return e;
    parent = fid;
  } while (*path);
  *result = parent;
  return EOK;
}
/* Called only after a generation transition authorized by the controller.
 * This checkpoint deliberately provides no native restart callback. */
static int split_reopen(void *context, const char *path, uint32_t *fid, uint64_t *qid) {
  (void)context;
  int e = walk_path(path, fid);
  if (e)
    return e;
  uint8_t body[8] = {0};
  struct hs_frame f;
  le32(body, *fid);
  e = rpc(12, body, sizeof body, 13, &f);
  if (e) {
    clunk(*fid);
    return e;
  }
  *qid = get64(f.body + 5);
  return 0;
}

static const struct hs_backend_ops split_ops = {.call = split_call, .reopen = split_reopen};

static int getattr_fid(uint32_t fid, struct hs_frame *frame) {
  uint8_t b[12] = {0};
  le32(b, fid);
  put64(b + 4, UINT64_C(0x7ff));
  return rpc(24, b, sizeof b, 25, frame);
}
static int watch_sample(struct mount_attr *a, const uint8_t *body) {
  struct hs_watch_stamp stamp = {
    .path = get64(body + 13), .version = get32(body + 9),
    .size = get64(body + 49), .mtime_sec = get64(body + HS_MTIME_SEC),
    .mtime_nsec = (uint32_t)get64(body + HS_MTIME_NS),
  };
  return hs_watch_sample(&a->watch, hs_attr_watchable(body), stamp);
}

static void watch_tick(void) {
  struct mount_attr *a = config_watch;
  uint64_t now;
  if (!a || a->watch.pending || split_idle_now(&now) || !hs_watch_tick(&a->watch, now))
    return;
  struct hs_frame f;
  if (getattr_fid(a->fid, &f) == EOK && watch_sample(a, f.body)) {
    /* Keep level-ready until the client acknowledges via a read on this FD.
     * This also covers select implementations that check readiness after a pulse. */
    a->watch.armed = 0;
    iofunc_notify_trigger(a->notify, 1, IOFUNC_NOTIFY_INPUT);
  }
}

static int mount_config_notify(resmgr_context_t *ctp, io_notify_t *msg, iofunc_ocb_t *ocb) {
  struct mount_attr *a = (struct mount_attr *)ocb->attr;
  if (!a->watch_config)
    return ENOSYS;
  if (config_watch && config_watch != a)
    return EBUSY;
  if (!a->watch.initialized)
    return EIO;
  uint64_t now;
  if (split_idle_now(&now))
    return EIO;
  int armed = 0;
  int result = iofunc_notify(ctp, msg, a->notify,
                            a->watch.pending ? _NOTIFY_COND_INPUT : 0, NULL, &armed);
  if (armed && !a->watch.armed) {
    config_watch = a;
    hs_watch_arm(&a->watch, now);
    puts("HOSTSHARE F2 CONFIG_ARMED");
  }
  return result;
}

static int mount_config_close_dup(resmgr_context_t *ctp, io_close_t *msg, iofunc_ocb_t *ocb) {
  struct mount_attr *a = (struct mount_attr *)ocb->attr;
  if (a->watch_config) {
    iofunc_notify_remove(ctp, a->notify);
    a->watch.armed = 0;
  }
  return iofunc_close_dup_default(ctp, msg, ocb);
}

static void refresh_metadata(iofunc_attr_t *attr, const uint8_t *body) {
  const uint64_t valid = get64(body);
  attr->inode = (ino_t)get64(body + 13); /* qid.path */
  if (valid & UINT64_C(0x200))
    attr->nbytes = get64(body + 49);
  if ((valid & UINT64_C(0x20)) && get64(body + HS_ATIME_NS) < 1000000000) {
    attr->atime = (time_t)get64(body + HS_ATIME_SEC);
    attr->atime_ns = (unsigned)get64(body + HS_ATIME_NS);
    attr->flags &= ~IOFUNC_ATTR_ATIME;
  }
  if ((valid & UINT64_C(0x40)) && get64(body + HS_MTIME_NS) < 1000000000) {
    attr->mtime = (time_t)get64(body + HS_MTIME_SEC);
    attr->mtime_ns = (unsigned)get64(body + HS_MTIME_NS);
    attr->flags &= ~IOFUNC_ATTR_MTIME;
  }
  if ((valid & UINT64_C(0x80)) && get64(body + HS_CTIME_NS) < 1000000000) {
    attr->ctime = (time_t)get64(body + HS_CTIME_SEC);
    attr->ctime_ns = (unsigned)get64(body + HS_CTIME_NS);
    attr->flags &= ~IOFUNC_ATTR_CTIME;
  }
}
static int mount_stat(resmgr_context_t *ctp, io_stat_t *msg, iofunc_ocb_t *ocb) {
  struct mount_attr *a = (struct mount_attr *)ocb->attr;
  struct hs_frame f;
  if (!mount_adapter && a->replay.generation != split.state.generation)
    return ESTALE;
  int e = getattr_fid(a->fid, &f);
  if (e)
    return e;
  refresh_metadata(&a->base, f.body);
  return iofunc_stat_default(ctp, msg, ocb);
}
static int mount_open(resmgr_context_t *ctp, io_open_t *msg, RESMGR_HANDLE_T *handle, void *extra) {
  (void)handle;
  (void)extra;
  uint8_t b[12] = {0};
  struct hs_frame f;
  int e;
  if ((msg->connect.ioflag & _IO_FLAG_WR) || (msg->connect.ioflag & (O_CREAT | O_TRUNC | O_APPEND)))
    return EROFS;
  if (!mount_adapter && strlen(msg->connect.path) >= HS_IPC_PATH)
    return ENAMETOOLONG;
  uint32_t fid;
  if ((e = walk_path(msg->connect.path, &fid)))
    return e;
  if ((e = getattr_fid(fid, &f))) {
    clunk(fid);
    return e;
  }
  mode_t mode = get32(f.body + 21);
  if (!S_ISREG(mode) && !S_ISDIR(mode)) {
    clunk(fid);
    return ENOTSUP;
  }
  struct mount_attr *a = calloc(1, sizeof *a);
  if (!a) {
    clunk(fid);
    return ENOMEM;
  }
  iofunc_attr_init(&a->base, (mode & S_IFMT) | (S_ISDIR(mode) ? 0555 : 0444), NULL, NULL);
  refresh_metadata(&a->base, f.body);
  a->fid = fid;
  if (mount_watch_config && S_ISREG(mode) && !strcmp(msg->connect.path, "config.txt")) {
    a->watch_config = 1;
    IOFUNC_NOTIFY_INIT(a->notify);
    watch_sample(a, f.body);
  }
  if (!mount_adapter) {
    a->replay.generation = split.state.generation;
    strcpy(a->replay.path, msg->connect.path);
  }
  memset(b, 0, 8);
  le32(b, fid);
  if ((e = rpc(12, b, 8, 13, &f))) {
    free(a);
    clunk(fid);
    return e;
  }
  if (!mount_adapter) {
    a->replay.fid = fid;
    a->replay.qid_path = get64(f.body + 5);
  }
  e = iofunc_open(ctp, msg, &a->base, NULL, NULL);
  if (e == EOK)
    e = iofunc_ocb_attach(ctp, msg, NULL, &a->base, NULL);
  if (e != EOK) {
    clunk(fid);
    free(a);
  }
  return e;
}
static int mount_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb) {
  int e = iofunc_read_verify(ctp, msg, ocb, NULL);
  if (e)
    return e;
  int xtype = msg->i.xtype & _IO_XTYPE_MASK;
  if (xtype != _IO_XTYPE_NONE && !(S_ISDIR(ocb->attr->mode) && xtype == _IO_XTYPE_READDIR))
    return ENOSYS;
  size_t limit = _IO_READ_GET_NBYTES(msg);
  if (limit > 4000)
    limit = 4000;
  if (!limit) {
    _IO_SET_READ_NBYTES(ctp, 0);
    return EOK;
  }
  struct mount_attr *a = (struct mount_attr *)ocb->attr;
  uint8_t b[16] = {0};
  struct hs_frame f;
  if (mount_pause_read && S_ISREG(a->base.mode)) {
    printf("HOSTSHARE MIDREAD_HANDLER_ENTER rcvid=%lld count=%zu offset=%lld DIAGNOSTIC_PAUSE_BEFORE_RPC\n",
           (long long)ctp->rcvid, limit, (long long)ocb->offset);
    sleep(30);
  }
  if (!mount_adapter && S_ISREG(a->base.mode)) {
    if (ocb->offset < 0 || ocb->offset > INT64_MAX - (int64_t)limit)
      return EOVERFLOW;
    a->replay.offset = (uint64_t)ocb->offset;
    size_t n;
    e = hs_backend_read(&split.state, &a->replay, mount_reply, limit, &n);
    a->fid = a->replay.fid;
    if (e)
      return e;
    ocb->offset = (off_t)a->replay.offset;
    _IO_SET_READ_NBYTES(ctp, n);
    if (a == config_watch)
      a->watch.pending = 0;
    return _RESMGR_PTR(ctp, mount_reply, n);
  }
  if (!mount_adapter && a->replay.generation != split.state.generation)
    return ESTALE; /* directory cookies are not replayable */
  le32(b, a->fid);
  put64(b + 4, ocb->offset);
  le32(b + 12, S_ISDIR(a->base.mode) ? 4000 : limit);
  if ((e = rpc(S_ISDIR(a->base.mode) ? 40 : 116, b, 16, S_ISDIR(a->base.mode) ? 41 : 117, &f)))
    return e;
  size_t n = 0;
  if (S_ISDIR(a->base.mode)) {
    size_t at = 4;
    while (at < f.body_length) {
      const uint8_t *d = f.body + at;
      size_t len;
      if (hs_9p_dirent(d, f.body_length - at, &len))
        return EIO;
      size_t rec = (offsetof(struct dirent, d_name) + len + 1 + 7) & ~(size_t)7;
      if (n + rec > limit) {
        if (!n)
          return EINVAL;
        break;
      }
      struct dirent *entry = (struct dirent *)(mount_reply + n);
      memset(entry, 0, rec);
      entry->d_ino = get64(d + 5);
      entry->d_offset = get64(d + 13);
      entry->d_reclen = rec;
      entry->d_namelen = len;
      memcpy(entry->d_name, d + 24, len);
      ocb->offset = entry->d_offset;
      n += rec;
      at += 24 + len;
    }
  } else {
    n = get32(f.body);
    if (n > limit)
      return EIO;
    memcpy(mount_reply, f.body + 4, n);
    ocb->offset += n;
  }
  _IO_SET_READ_NBYTES(ctp, n);
  if (a == config_watch)
    a->watch.pending = 0;
  return _RESMGR_PTR(ctp, mount_reply, n);
}
static int mount_close(resmgr_context_t *ctp, void *reserved, iofunc_ocb_t *ocb) {
  struct mount_attr *a = (struct mount_attr *)ocb->attr;
  if (a->watch_config) {
    iofunc_notify_remove(NULL, a->notify);
    if (a == config_watch)
      config_watch = NULL;
  }
  if (mount_adapter || a->replay.generation == split.state.generation)
    clunk(a->fid);
  int e = iofunc_close_ocb_default(ctp, reserved, ocb);
  free(a);
  return e;
}
static int mount_write(resmgr_context_t *ctp, io_write_t *msg, iofunc_ocb_t *ocb) {
  (void)ctp;
  (void)msg;
  (void)ocb;
  return EROFS;
}
static int mount_drop_privileges(int keep_interrupt) {
  if (ThreadCtl(_NTO_TCTL_IO_LEVEL, (void *)(uintptr_t)_NTO_IO_LEVEL_NONE) < 0) {
    perror("drop IO level");
    return 1;
  }
  unsigned deny = PROCMGR_ADN_ROOT | PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK;
  if (procmgr_ability(0, (keep_interrupt ? PROCMGR_ADN_NONROOT | PROCMGR_AOP_ALLOW : deny) | PROCMGR_AID_INTERRUPT,
                      deny | PROCMGR_AID_IO, deny | PROCMGR_AID_MEM_PHYS, deny | PROCMGR_AID_PATHSPACE,
                      PROCMGR_AID_EOL) < 0) {
    perror("drop abilities");
    return 1;
  }
  if (setgroups(0, NULL) < 0 || setgid(65534) < 0 || setuid(65534) < 0) {
    perror("drop uid/gid");
    return 1;
  }
  int io = ThreadCtl(_NTO_TCTL_IO_LEVEL, (void *)(uintptr_t)_NTO_IO_LEVEL_1);
  int io_errno = errno;
  if (io == 0) {
    ThreadCtl(_NTO_TCTL_IO_LEVEL, (void *)(uintptr_t)_NTO_IO_LEVEL_NONE);
    puts("HOSTSHARE PRIVILEGE IO reacquire unexpectedly allowed");
    return 1;
  }
  int root = setuid(0);
  int root_errno = errno;
  printf(
      "HOSTSHARE PRIVILEGE uid=%u euid=%u gid=%u IO_REACQUIRE_RC=%d errno=%d ROOT_REACQUIRE_RC=%d errno=%d\n",
      (unsigned)getuid(), (unsigned)geteuid(), (unsigned)getgid(), io, io_errno, root, root_errno);
  if (!keep_interrupt)
    puts("HOSTSHARE SPLIT_FRONTEND ABILITIES IO,MEM_PHYS,PATHSPACE,INTERRUPT denied");
  else
    puts(
      "HOSTSHARE ABILITIES deny-lock IO,MEM_PHYS,PATHSPACE root+nonroot; INTERRUPT explicitly retained nonroot for existing IRQ; other abilities NOT exhaustively audited");
  return getuid() == 65534 && geteuid() == 65534 && io < 0 && root < 0 ? 0 : 1;
}
static volatile sig_atomic_t mount_stop;
static void mount_signal(int signo) {
  (void)signo;
  mount_stop = 1;
}
static int mountpoint_available(const char *mountpoint) {
  struct stat existing;
  if (lstat(mountpoint, &existing) == 0 || errno != ENOENT) {
    fprintf(stderr, "Mountpoint collision or inaccessible\n");
    return 1;
  }
  char prefix[256];
  strcpy(prefix, mountpoint);
  for (char *p = prefix + 1; *p; p++)
    if (*p == '/') {
      *p = 0;
      if (lstat(prefix, &existing)) {
        if (errno != ENOENT) {
          fprintf(stderr, "HOSTSHARE MOUNT_PREFLIGHT parent=%s errno=%d\n", prefix, errno);
          return 1;
        }
        /* QNX synthetic namespace: resmgr_attach may register absent prefixes. */
      } else if (!S_ISDIR(existing.st_mode) || S_ISLNK(existing.st_mode)) {
        fprintf(stderr, "HOSTSHARE MOUNT_PREFLIGHT parent=%s not-ordinary-directory\n", prefix);
        return 1;
      }
      *p = '/';
    }
  return 0;
}
static int serve_mount(struct adapter *a, int drop, const char *mountpoint, int watch_config) {
  if (mountpoint_available(mountpoint))
    return 1;
  mount_adapter = a;
  mount_watch_config = watch_config;
  dispatch_t *dpp = dispatch_create();
  if (!dpp) {
    perror("dispatch_create");
    return 1;
  }
  resmgr_connect_funcs_t connect;
  resmgr_io_funcs_t io;
  resmgr_attr_t r = {0};
  iofunc_attr_t root;
  iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect, _RESMGR_IO_NFUNCS, &io);
  connect.open = mount_open;
  io.chmod = NULL;
  io.chown = NULL;
  io.utime = NULL;
  io.read = mount_read;
  io.stat = mount_stat;
  io.write = mount_write;
  io.close_ocb = mount_close;
  if (mount_watch_config) {
    io.notify = mount_config_notify;
    io.close_dup = mount_config_close_dup;
  }
  iofunc_attr_init(&root, S_IFDIR | 0555, NULL, NULL);
  r.nparts_max = 1;
  r.msg_max_size = 8192;
  int attach_id;
  if ((attach_id = resmgr_attach(dpp, &r, mountpoint, _FTYPE_ANY, _RESMGR_FLAG_DIR, &connect, &io, &root)) <
      0) {
    perror("resmgr_attach");
    return 1;
  }
  dispatch_context_t *ctp = dispatch_context_alloc(dpp);
  if (!ctp) {
    resmgr_detach(dpp, attach_id, 0);
    dispatch_destroy(dpp);
    return 1;
  }
  struct sigaction sa = {0};
  sa.sa_handler = mount_signal;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGINT, &sa, NULL);
  if (drop) {
    if (a)
      a->privileges_reduced = 1;
    if (mount_drop_privileges(a != NULL)) {
      resmgr_detach(dpp, attach_id, 0);
      dispatch_context_free(ctp);
      dispatch_destroy(dpp);
      return 1;
    }
  }
  int result = 0;
  if (split_idle) {
    split_idle->frontend = getpid();
    if (!hs_idle_move(split_idle, HS_WARMUP, HS_OPEN))
      result = 1;
  }
  if (!result)
    printf("HOSTSHARE MOUNT READY %s READONLY\n", mountpoint);
  while (!mount_stop && !result) {
    /* A receive timeout counts as a drain observation only if the gate
     * was already closed before entering dispatch_block. */
    int draining = split_idle && hs_idle_phase(split_idle) == HS_DRAIN;
    if (mount_watch_config)
      watch_tick();
    uint64_t timeout = config_watch && config_watch->watch.armed ?
                       UINT64_C(100000000) : UINT64_C(500000000);
    if (TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, NULL, &timeout, NULL) < 0) {
      result = 1;
      break;
    }
    dispatch_context_t *next = dispatch_block(ctp);
    if (!next) {
      if (errno == ETIMEDOUT && draining)
        hs_idle_front(split_idle, getpid(), !split.state.fenced, split.state.serial);
      if (errno == EINTR || errno == ETIMEDOUT)
        continue;
      perror("dispatch_block");
      result = 1;
      break;
    }
    ctp = next;
    if (mount_watch_config && ctp->message_context.rcvid < 0)
      continue;
    if (split_idle) {
      int rcvid = ctp->message_context.rcvid;
      if (rcvid < 0) {
        if (draining)
          hs_idle_front(split_idle, getpid(), !split.state.fenced, split.state.serial);
        continue;
      }
      if (mount_stop || !hs_idle_move(split_idle, HS_OPEN, HS_HANDLER)) {
        hs_idle_fence(split_idle);
        if (rcvid > 0)
          MsgError(rcvid, EIO);
        continue;
      }
    }
    dispatch_handler(ctp);
    if (split_idle)
      hs_idle_handler_done(split_idle);
  }
  if (split_idle)
    hs_idle_fence(split_idle);
  int detached = resmgr_detach(dpp, attach_id, 0);
  dispatch_context_free(ctp);
  dispatch_destroy(dpp);
  if ((split_idle || rpc_worker.epoch) && detached < 0)
    result = 1;
  if (!result)
    puts("HOSTSHARE MOUNT TERM_DETACHED");
  return result;
}
