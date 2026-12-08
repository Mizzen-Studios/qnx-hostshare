/* Disposable frame validator. Transport and wire-session state stay in owner. */
#ifndef HS_RPC_WORKER_H
#define HS_RPC_WORKER_H
#include "backend_ipc.h"
#include <sys/types.h>
#define HS_R2_SCOPE "between-request RPC worker replacement, with the PCI/IRQ/DMA owner kept alive"
struct hs_worker_link { int fd; pid_t factory, worker; uint64_t epoch; pid_t last_reaped; int last_signal; };
int hs_worker_open(struct hs_worker_link *, int (*isolate)(void));
int hs_worker_validate(struct hs_worker_link *, const uint8_t *, size_t, uint64_t, uint64_t);
int hs_worker_rotate(struct hs_worker_link *);
int hs_worker_close(struct hs_worker_link *);
#endif
