/* Apache-2.0. Private depth-one IPC, same-binary frontend/backend ABI. */
#ifndef HS_BACKEND_IPC_H
#define HS_BACKEND_IPC_H
#include "hostshare.h"

#define HS_IPC_MSIZE 4096u
#define HS_IPC_DATA (HS_IPC_MSIZE - 11u)
#define HS_IPC_PATH 1024u

/* Byte envelope: LE generation[8], LE serial[8], then exactly one 9P frame.
 * Nonzero counters, no wrap. No DMA address or caller pointer crosses IPC. */
#define HS_IPC_HEADER 16u
#define HS_IPC_MAX (HS_IPC_HEADER + HS_IPC_MSIZE)
int hs_ipc_request(uint8_t *, size_t *, uint64_t, uint64_t, uint8_t, uint16_t,
                   const void *, size_t);
int hs_ipc_decode_request(const uint8_t *, size_t, uint64_t, uint64_t,
                          struct hs_frame *, uint8_t *);
int hs_ipc_reply(uint8_t *, size_t *, uint64_t, uint64_t, uint8_t, uint16_t,
                 const void *, size_t);
int hs_ipc_decode_reply(const uint8_t *, size_t, uint64_t, uint64_t, uint8_t,
                        uint16_t, struct hs_frame *);

/* Backend receive-side state. Reserve a serial before touching the device.
 * The caller must stop servicing requests after any uncertain queue result. */
struct hs_backend_peer {
  uint64_t generation, serial;
  int fenced;
};
int hs_backend_accept(struct hs_backend_peer *, const uint8_t *, size_t,
                      struct hs_frame *, uint8_t *);

/* The owner serializes calls and preserves DMA until its platform proves safe
 * release. Neither a transport failure nor a worker's reply is reset proof. */
enum hs_ipc_result { HS_IPC_OK, HS_IPC_DEAD, HS_IPC_UNCERTAIN };
struct hs_backend_ops {
  enum hs_ipc_result (*call)(void *, const uint8_t *, size_t, uint8_t *, size_t *);
  /* Optional pre-send liveness check. DEAD requires an authoritative reap,
   * not an IPC error, PID absence, or a worker self-report. */
  enum hs_ipc_result (*probe)(void *, uint64_t);
  /* Called while fenced, only after DEAD. Success requires exclusive
   * reacquisition, uninterrupted DMA pinning, reset and queue-disabled
   * readback, bus mastering off and old IRQ ownership gone. This callback
   * must not clear queue memory or start the replacement queue. */
  int (*quiesce)(void *, uint64_t);
  /* May initialize the queue only after quiesce succeeds. Stage the new
   * link and complete VERSION/ATTACH; return the last handshake serial.
   * On failure retain DMA and do not expose the link to client operations. */
  int (*attach)(void *, uint64_t, uint64_t *);
  /* Mid-RPC replay is off unless explicitly enabled by the platform. */
  int replay_inflight;
  /* Rewalk/lopen; return qid.path for comparison. Failure fences the frontend. */
  int (*reopen)(void *, const char *, uint32_t *, uint64_t *);
};
struct hs_frontend {
  const struct hs_backend_ops *ops;
  void *context;
  uint64_t generation, serial;
  int fenced;
};
struct hs_read_handle {
  char path[HS_IPC_PATH];
  uint64_t generation, qid_path, offset;
  uint32_t fid;
};
/* Regular files only. Returns local errno; offset/data unchanged on failure.
 * A lost READ gets at most one replay if opted in; directory cookies are
 * not replayable. At most one generation transition per call. */
int hs_backend_read(struct hs_frontend *, struct hs_read_handle *,
                    void *, size_t, size_t *);
#endif
