/* Apache-2.0 */
#include "backend_ipc.h"
#include <errno.h>
#include <string.h>

static uint64_t le(const uint8_t *p, unsigned n) {
  uint64_t v = 0;
  for (unsigned i = 0; i < n; ++i)
    v |= (uint64_t)p[i] << (8 * i);
  return v;
}

static void put(uint8_t *p, uint64_t v, unsigned n) {
  for (unsigned i = 0; i < n; ++i)
    p[i] = (uint8_t)(v >> (8 * i));
}

static int envelope(const uint8_t *p, size_t n, uint64_t generation, uint64_t serial) {
  return p && n >= HS_IPC_HEADER + 7 && n <= HS_IPC_MAX && generation && serial &&
         le(p, 8) == generation && le(p + 8, 8) == serial;
}

static int pack(uint8_t *p, size_t *n, uint64_t generation, uint64_t serial,
                uint8_t kind, uint16_t tag, const void *body, size_t len) {
  size_t frame;
  if (!p || !n || !generation || !serial ||
      hs_9p_encode(p + HS_IPC_HEADER, HS_IPC_MSIZE, HS_IPC_MSIZE,
                   kind, tag, body, len, &frame))
    return -1;
  put(p, generation, 8);
  put(p + 8, serial, 8);
  *n = HS_IPC_HEADER + frame;
  return 0;
}

int hs_ipc_decode_request(const uint8_t *p, size_t n, uint64_t generation,
                          uint64_t serial, struct hs_frame *f, uint8_t *reply) {
  if (!f || !reply || !envelope(p, n, generation, serial))
    return -1;
  p += HS_IPC_HEADER;
  uint8_t kind = p[4];
  switch (kind) {
  case 100: case 104: case 110: case 12:
  case 116: case 40: case 24: case 120:
    break;
  default:
    return -1;
  }
  if (hs_9p_decode(p, n - HS_IPC_HEADER, HS_IPC_MSIZE, (uint16_t)le(p + 5, 2), kind, f))
    return -1;
  /* Do not forward authentication fids or write/create/truncate/open flags. */
  if ((kind == 104 && le(f->body + 4, 4) != HS_NOFID) ||
      (kind == 12 && le(f->body + 4, 4) != 0) ||
      ((kind == 116 || kind == 40) && le(f->body + 12, 4) > HS_IPC_DATA) ||
      (kind == 100 && le(f->body, 4) > HS_IPC_MSIZE))
    return -1;
  *reply = kind + 1;
  return 0;
}

int hs_ipc_request(uint8_t *p, size_t *n, uint64_t generation, uint64_t serial,
                   uint8_t kind, uint16_t tag, const void *body, size_t len) {
  struct hs_frame f;
  uint8_t reply;
  if (pack(p, n, generation, serial, kind, tag, body, len))
    return -1;
  return hs_ipc_decode_request(p, *n, generation, serial, &f, &reply);
}

int hs_ipc_reply(uint8_t *p, size_t *n, uint64_t generation, uint64_t serial,
                 uint8_t kind, uint16_t tag, const void *body, size_t len) {
  switch (kind) {
  case 7: case 101: case 105: case 111: case 13:
  case 117: case 41: case 25: case 121:
    return pack(p, n, generation, serial, kind, tag, body, len);
  default:
    return -1;
  }
}

int hs_ipc_decode_reply(const uint8_t *p, size_t n, uint64_t generation,
                        uint64_t serial, uint8_t kind, uint16_t tag, struct hs_frame *f) {
  if (!envelope(p, n, generation, serial))
    return -1;
  return hs_9p_decode(p + HS_IPC_HEADER, n - HS_IPC_HEADER,
                     HS_IPC_MSIZE, tag, kind, f);
}

int hs_backend_accept(struct hs_backend_peer *peer, const uint8_t *request, size_t n,
                      struct hs_frame *f, uint8_t *reply) {
  if (!peer || peer->fenced)
    return -1;
  if (peer->serial == UINT64_MAX ||
      hs_ipc_decode_request(request, n, peer->generation, peer->serial + 1, f, reply)) {
    peer->fenced = 1;
    return -1;
  }
  ++peer->serial;
  return 0;
}

static int reopen(struct hs_frontend *front, struct hs_read_handle *h) {
  uint32_t fid;
  uint64_t qid;
  int e = front->ops->reopen(front->context, h->path, &fid, &qid);
  if (e) {
    front->fenced = 1;
    return e;
  }
  if (qid != h->qid_path || fid == HS_NOFID) {
    /* No close hook in this controller. Fence rather than leak repeated fids. */
    front->fenced = 1;
    return ESTALE;
  }
  h->fid = fid;
  h->generation = front->generation;
  return 0;
}

static int recover(struct hs_frontend *front) {
  uint64_t serial = 0;
  front->fenced = 1;
  if (front->generation == UINT64_MAX || !front->ops->quiesce || !front->ops->attach ||
      front->ops->quiesce(front->context, front->generation) ||
      front->ops->attach(front->context, front->generation + 1, &serial) ||
      serial < 2 || serial == UINT64_MAX)
    return EIO;
  ++front->generation;
  front->serial = serial;
  front->fenced = 0;
  return 0;
}

int hs_backend_read(struct hs_frontend *front, struct hs_read_handle *h,
                    void *out, size_t count, size_t *received) {
  uint8_t request[HS_IPC_MAX], reply[HS_IPC_MAX], body[16];
  if (!received)
    return EINVAL;
  *received = 0;
  if (!front || !h || !front->ops || !front->ops->call || !front->ops->reopen ||
      (!out && count) || count > HS_IPC_DATA || count > UINT64_MAX - h->offset ||
      !memchr(h->path, 0, sizeof h->path) || !h->generation ||
      h->generation > front->generation || h->fid == HS_NOFID)
    return EINVAL;
  if (front->fenced)
    return EIO;
  if (!count)
    return 0;
  const uint64_t saved_offset = h->offset;
  int transitioned = 0;
  if (front->ops->probe) {
    enum hs_ipc_result state = front->ops->probe(front->context, front->generation);
    if (state == HS_IPC_DEAD) {
      if (recover(front))
        return EIO;
      transitioned = 1;
    } else if (state != HS_IPC_OK) {
      front->fenced = 1;
      return EIO;
    }
  }
  for (;;) {
    if (h->generation != front->generation) {
      int e = reopen(front, h);
      if (e)
        return e;
    }
    if (front->serial == UINT64_MAX)
      break;
    const uint64_t serial = ++front->serial;
    const uint16_t tag = (uint16_t)(serial % (HS_NOTAG - 1u) + 1u);
    put(body, h->fid, 4);
    put(body + 4, saved_offset, 8);
    put(body + 12, count, 4);
    size_t n = 0, r = sizeof reply;
    struct hs_frame f;
    if (hs_ipc_request(request, &n, front->generation, serial, 116, tag, body, sizeof body))
      break;
    enum hs_ipc_result result = front->ops->call(front->context, request, n, reply, &r);
    if (result == HS_IPC_OK) {
      if (hs_ipc_decode_reply(reply, r, front->generation, serial, 117, tag, &f))
        break;
      if (f.kind == 7)
        return hs_9p_errno((uint32_t)le(f.body, 4));
      size_t got = f.body_length - 4;
      if (got > count)
        break;
      memcpy(out, f.body + 4, got);
      h->offset = saved_offset + got;
      *received = got;
      return 0;
    }
    if (result != HS_IPC_DEAD || transitioned || !front->ops->replay_inflight)
      break;
    if (recover(front))
      return EIO;
    transitioned = 1;
  }
  front->fenced = 1;
  return EIO;
}
