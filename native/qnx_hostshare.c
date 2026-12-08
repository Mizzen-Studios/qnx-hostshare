/* Original QNX8/QEMU-only bounded read-only diagnostic; no SDK source. */
#include "hostshare.h"
#include "handoff_config.h"
#include <pci/pci.h>
#include <pci/cap_msix.h>
#include <sys/neutrino.h>
#include <sys/mman.h>
#include <sys/siginfo.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
struct adapter {
  volatile uint8_t *common, *isr, *notify;
  uint32_t multiplier;
  uint8_t *dma;
  off_t physical;
  int channel, connection, interrupt, irq;
  int msix, privileges_reduced, split_backend, remote_error;
  uint64_t ipc_serial;
  uint16_t avail, used;
  volatile uint16_t *doorbell;
};
static uint16_t r16(volatile uint8_t *p) { return *(volatile uint16_t *)p; }
static uint32_t r32(volatile uint8_t *p) { return *(volatile uint32_t *)p; }
static void w16(volatile uint8_t *p, uint16_t n) { *(volatile uint16_t *)p = n; }
static void w32(volatile uint8_t *p, uint32_t n) { *(volatile uint32_t *)p = n; }
static void w64(volatile uint8_t *p, uint64_t n) { *(volatile uint64_t *)p = n; }
static void le32(uint8_t *p, uint32_t n) {
  for (int i = 0; i < 4; i++)
    p[i] = (uint8_t)(n >> (i * 8));
}
static uint32_t get32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static int exchange(struct adapter *a, uint8_t type, uint16_t tag, const uint8_t *body, size_t len,
                    uint8_t reply, struct hs_frame *frame) {
  uint8_t *tx = a->dma + 8192, *rx = a->dma + 12288;
  size_t n;
  struct hs_desc *d = (struct hs_desc *)a->dma;
  struct _pulse pulse;
  a->remote_error = 0;
  if (hs_9p_encode(tx, 4096, 4096, type, tag, body, len, &n))
    return EIO;
  memset(rx, 0, 4096);
  d[0] = (struct hs_desc){(uint64_t)a->physical + 8192, (uint32_t)n, 1, 1};
  d[1] = (struct hs_desc){(uint64_t)a->physical + 12288, 4096, 2, 0};
  w16(a->dma + 128 + 4 + 2 * (a->avail % 8), 0);
  __sync_synchronize();
  if (a->split_backend)
    printf("HOSTSHARE RPC_INFLIGHT pid=%ld generation=1 serial=%llu type=%u tag=%u\n",
           (long)getpid(), (unsigned long long)a->ipc_serial, type, tag);
  a->avail++;
  w16(a->dma + 130, a->avail);
  __sync_synchronize();
  *a->doorbell = 0;
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  uint64_t deadline = (uint64_t)now.tv_sec * 1000000000 + now.tv_nsec + UINT64_C(3000000000);
  unsigned shared_pulses = 0;
  uint32_t id, count;
  for (;;) {
    clock_gettime(CLOCK_MONOTONIC, &now);
    uint64_t current = (uint64_t)now.tv_sec * 1000000000 + now.tv_nsec;
    if (current >= deadline) {
      fprintf(stderr, "IRQ deadline shared=%u\n", shared_pulses);
      return EIO;
    }
    uint64_t timeout = deadline - current;
    if (TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, NULL, &timeout, NULL) < 0)
      return EIO;
    if (MsgReceivePulse(a->channel, &pulse, sizeof pulse, NULL) < 0) {
      perror("IRQ pulse wait");
      return EIO;
    }
    uint16_t used = r16(a->dma + 4098);
    __sync_synchronize();
    uint8_t isr = *a->isr;
    if (InterruptUnmask(a->irq, a->interrupt) < 0) {
      perror("InterruptUnmask");
      return EIO;
    }
    if (pulse.code != _PULSE_CODE_MINAVAIL + 1)
      return EIO;
    if (used == a->used) {
      shared_pulses++;
      continue;
    }
    if (used != (uint16_t)(a->used + 1)) {
      fprintf(stderr, "IRQ/used mismatch isr=%u used=%u\n", isr, used);
      return EIO;
    }
    if (!a->msix && !(isr & 1))
      printf("HOSTSHARE ISR_HINT_ZERO used=%u\n", used);
    size_t entry = 4100 + 8 * (a->used % 8);
    id = r32(a->dma + entry);
    count = r32(a->dma + entry + 4);
    a->used++;
    break;
  }
  if (shared_pulses)
    printf("HOSTSHARE SHARED_PULSES ignored=%u\n", shared_pulses);
  if (id != 0 || count < 7 || count > 4096 || hs_9p_decode(rx, count, 4096, tag, reply, frame))
    return EIO;
  if (frame->kind == 7) {
    a->remote_error = 1;
    fprintf(stderr, "9P remote errno=%u\n", get32(frame->body));
    return hs_9p_errno(get32(frame->body));
  }
  printf("HOSTSHARE IRQ_PULSE type=%u reply=%u bytes=%u\n", type, frame->kind, count);
  return 0;
}
#include "rpc_worker.h"
static struct hs_worker_link rpc_worker = {.fd = -1};
static sigset_t worker_rotate_signals;
#include "hostshare_supervisor.h"
#include "hostshare_split.h"
#include "hostshare_mount.h"

/* The disposable worker factory forks before any DMA, BAR, PCI or IRQ setup. */
static int isolate_rpc_factory(void) {
  unsigned deny = PROCMGR_ADN_ROOT | PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK;
  if (ThreadCtl(_NTO_TCTL_IO_LEVEL, (void *)(uintptr_t)_NTO_IO_LEVEL_NONE) < 0 ||
      procmgr_ability(0, deny | PROCMGR_AID_IO, deny | PROCMGR_AID_MEM_PHYS,
                      deny | PROCMGR_AID_INTERRUPT, deny | PROCMGR_AID_PATHSPACE,
                      PROCMGR_AID_EOL) < 0 || setgroups(0, NULL) < 0 ||
      setgid(65534) < 0 || setuid(65534) < 0)
    return -1;
  return getuid() == 65534 && geteuid() == 65534 && getgid() == 65534 ? 0 : -1;
}

/* Full reset with explicit queue-0 readback, before touching ring memory.
 * This is a device-side gate; it cannot prove old process or IRQ ownership. */
static int split_reset_queue(struct adapter *a) {
  a->common[20] = 0;
  __sync_synchronize();
  for (int i = 0; i <= 100; ++i) {
    if (!a->common[20]) {
      w16(a->common + 22, 0);
      __sync_synchronize();
      if (!a->common[20] && !r16(a->common + 28))
        return 0;
    }
    if (i < 100)
      usleep(1000);
  }
  return -1;
}

static int split_frontend(const struct hs_options *options, const struct adapter *a,
                          pid_t backend, int ready) {
  split.backend = backend;
  char token;
  ssize_t n;
  if (split_idle) {
    /* One private writer: only the exact worker inherits this pipe end.
     * The supervisor will not reap it until ConnectAttach has returned. */
    struct split_start_frame endpoint;
    struct pollfd startup = {ready, POLLIN, 0};
    if (poll(&startup, 1, 10000) <= 0 ||
        read(ready, &endpoint, sizeof endpoint) != sizeof endpoint ||
        endpoint.worker <= 0 || endpoint.channel < 0 || getppid() != split_owner ||
        hs_idle_phase(split_idle) != HS_WARMUP) {
      close(ready);
      hs_idle_fence(split_idle);
      return 1;
    }
    split.backend = backend = endpoint.worker;
    split.channel = endpoint.channel;
    n = 1;
    token = 'R';
  } else {
    do {
      n = read(ready, &token, 1);
    } while (n < 0 && errno == EINTR);
  }
  close(ready);
  if (n == 1 && token == 'S')
    return 1; /* initialization failed, but backend confirmed quiescence */
  int rc = 1;
  if (n == 1 && token == 'R') {
    split.coid = ConnectAttach(0, backend, split.channel, _NTO_SIDE_CHANNEL, 0);
    if (split_idle)
      atomic_store(&split_idle->endpoint_checked, 1);
    if (split.coid >= 0) {
      /* No BAR mappings or PCI handle were created before fork. Keep the
       * shared DMA mapping but do not let the frontend write to it. */
      uint8_t version[14] = {0}, attach[20] = {0};
      struct hs_frame f;
      split.state.generation = 1;
      split.state.ops = &split_ops;
      le32(version, HS_IPC_MSIZE);
      version[4] = 8;
      memcpy(version + 6, "9P2000.L", 8);
      le32(attach, 1);
      le32(attach + 4, HS_NOFID);
      attach[8] = 4;
      memcpy(attach + 10, "root", 4);
      if (split_dma_matches(a) &&
          !mprotect(a->dma, SPLIT_DMA_SIZE, PROT_READ) &&
          !split_rpc(100, HS_NOTAG, version, sizeof version, 101, &f) &&
          f.body_length == sizeof version && !memcmp(f.body, version, sizeof version) &&
          !split_rpc(104, 1, attach, sizeof attach, 105, &f)) {
        puts("HOSTSHARE SPLIT_DMA matching_contiguous_extent=16384");
        printf("HOSTSHARE SPLIT_FRONTEND pid=%ld backend=%ld generation=1\n",
               (long)getpid(), (long)backend);
        rc = serve_mount(NULL, 1, options->mountpoint, options->watch_config);
      }
      if (split_idle) {
        hs_idle_fence(split_idle);
        ConnectDetach(split.coid);
        return rc;
      }
      token = 0;
      if (split_send(&token, 1, NULL, 0) == 0) {
        ConnectDetach(split.coid);
        return rc;
      }
    }
  }
  if (split_idle) {
    hs_idle_fence(split_idle);
    return rc; /* supervisor retains DMA */
  }
  puts("HOSTSHARE SPLIT_FENCED quiescence unacknowledged; retain DMA until VM stop");
  for (;;)
    pause();
}

int mount_conformance(const char *path);
int mount_checksum(const char *path);
int mount_read_once(const char *path);
int mount_reload_config(const char *path);
int mount_same_fd(const char *path, const char *grant);
int main(int argc, char **argv) {
  if (argc == 3 && !strcmp(argv[1], "--conformance"))
    return mount_conformance(argv[2]);
  if (argc == 3 && !strcmp(argv[1], "--checksum"))
    return mount_checksum(argv[2]);
  if (argc == 3 && !strcmp(argv[1], "--read-once"))
    return mount_read_once(argv[2]);
  if (argc == 3 && !strcmp(argv[1], "--reload-config"))
    return mount_reload_config(argv[2]);
  if (argc == 4 && !strcmp(argv[1], "--same-fd"))
    return mount_same_fd(argv[2], argv[3]);
  struct hs_options options;
  if (hs_options_parse(argc, argv, &options)) {
    fprintf(stderr, "Invalid arguments/tag/mountpoint\n");
    return 2;
  }
  setvbuf(stdout, NULL, _IONBF, 0);
  if (options.mount) {
    puts("HOSTSHARE MOUNT_PREFLIGHT BEGIN");
    if (mountpoint_available(options.mountpoint))
      return 2;
    puts("HOSTSHARE MOUNT_PREFLIGHT PASS");
  }
  struct adapter a = {.dma = MAP_FAILED, .channel = -1, .connection = -1, .interrupt = -1, .irq = -1};
  pci_ba_t bars[6] = {{0}};
  int_t nb = 6;
  uint8_t config[256], body[256];
  uint64_t sizes[6] = {0};
  void *maps[6] = {0};
  size_t maplen[6] = {0};
  struct hs_region regions[4];
  struct hs_frame frame;
  pci_err_t error = PCI_ERR_OK;
  pci_devhdl_t h = NULL;
  pci_cap_t mcap = NULL;
  int menabled = 0;
  pci_cmd_t original = 0, current = 0;
  int changed = 0, rc = 1;
  size_t contiguous = 0;
  uint64_t selected;
  uint16_t taglen;
  const uint8_t *tag;
  pci_bdf_t bdf = PCI_BDF_NONE;
  int ready[2] = {-1, -1};
  struct split_identity pinned;
  if (options.stable_worker) {
    signal(SIGPIPE, SIG_IGN);
    sigemptyset(&worker_rotate_signals);
    sigaddset(&worker_rotate_signals, SIGUSR1);
    if (sigprocmask(SIG_BLOCK, &worker_rotate_signals, NULL) ||
        hs_worker_open(&rpc_worker, isolate_rpc_factory))
      goto done;
    printf("HOSTSHARE R2 scope=%s owner=%ld worker=%ld epoch=1 factory=%ld\n",
           HS_R2_SCOPE, (long)getpid(), (long)rpc_worker.worker, (long)rpc_worker.factory);
  }
  if (options.split) {
    a.dma = mmap(NULL, SPLIT_DMA_SIZE, PROT_READ | PROT_WRITE | PROT_NOCACHE,
                 MAP_SHARED | MAP_ANON | MAP_PHYS, NOFD, 0);
    if (a.dma == MAP_FAILED ||
        mem_offset(a.dma, NOFD, SPLIT_DMA_SIZE, &a.physical, &contiguous) < 0 ||
        a.physical < 0 || contiguous < SPLIT_DMA_SIZE)
      goto done;
    if (options.idle_barrier && split_idle_prepare())
      goto done;
    if (options.supervised &&
        (split_read_identity(split_find_device(), &pinned) || split_supervise(&a, &pinned, &options)))
      goto done;
    if (split_idle) {
      ready[1] = split_start[1];
      split.frontend = split_supervised_front;
      if ((split.channel = ChannelCreate(0)) < 0)
        goto done;
    } else {
      if ((split.channel = ChannelCreate(0)) < 0 || pipe(ready))
        goto done;
      pid_t backend = getpid();
      split.frontend = fork();
      if (split.frontend < 0)
        goto done;
      if (!split.frontend) {
        if (rpc_worker.fd >= 0)
          close(rpc_worker.fd);
        close(ready[1]);
        _exit(split_frontend(&options, &a, backend, ready[0]));
      }
      close(ready[0]);
      ready[0] = -1;
    }
    signal(SIGPIPE, SIG_IGN);
    a.split_backend = 1;
  }
  puts("HOSTSHARE NATIVE BEGIN");
  if (ThreadCtl(_NTO_TCTL_IO_LEVEL, (void *)(uintptr_t)_NTO_IO_LEVEL_1) < 0) {
    perror("IO_LEVEL");
    goto done;
  }
  bdf = options.supervised ? pinned.bdf : split_find_device();
  if (bdf == PCI_BDF_NONE) {
    fprintf(stderr, "HOSTSHARE virtio-9p PCI device not found; check QEMU readonly export wiring\n");
    goto done;
  }
  h = pci_device_attach(bdf, pci_attachFlags_e_EXCLUSIVE, &error);
  if (!h) {
    fprintf(stderr, "HOSTSHARE virtio-9p PCI attach failed: %s\n", pci_strerror(error));
    goto done;
  }
  if (options.supervised) {
    struct split_identity actual;
    if (split_read_identity(bdf, &actual) ||
        memcmp(actual.ids, pinned.ids, sizeof pinned.ids) || !split_dma_matches(&a)) {
      puts("HOSTSHARE SUPERVISOR_IDENTITY_REJECTED");
      goto done;
    }
    printf("HOSTSHARE SUPERVISOR_IDENTITY_MATCH bdf=%u extent=%d\n",
           (unsigned)bdf, SPLIT_DMA_SIZE);
  }
  if ((error = pci_device_read_ba(h, &nb, bars, pci_reqType_e_UNSPECIFIED)) != PCI_ERR_OK || nb < 0 || nb > 6)
    goto done;
  for (int i = 0; i < 256; i++)
    if (pci_device_cfg_rd8(bdf, (unsigned)i, &config[i]) != PCI_ERR_OK)
      goto done;
  for (int i = 0; i < nb; i++)
    if (bars[i].bar_num < 6 && bars[i].type == pci_asType_e_MEM)
      sizes[bars[i].bar_num] = bars[i].size;
  if (hs_caps(config, sizes, regions)) {
    puts("HOSTSHARE modern caps rejected");
    goto done;
  }
  for (int k = 0; k < 4; k++) {
    unsigned bar = regions[k].bar;
    if (maps[bar])
      continue;
    for (int i = 0; i < nb; i++)
      if (bars[i].bar_num == (int_t)bar) {
        if (bars[i].size > 16777216)
          goto done;
        maplen[bar] = (size_t)bars[i].size;
        maps[bar] =
            mmap_device_memory(NULL, maplen[bar], PROT_READ | PROT_WRITE | PROT_NOCACHE, 0, bars[i].addr);
        if (maps[bar] == MAP_FAILED) {
          maps[bar] = NULL;
          perror("BAR mmap");
          goto done;
        }
      }
    if (!maps[bar])
      goto done;
  }
  a.common = (volatile uint8_t *)maps[regions[0].bar] + regions[0].offset;
  a.notify = (volatile uint8_t *)maps[regions[1].bar] + regions[1].offset;
  a.multiplier = regions[1].multiplier;
  a.isr = (volatile uint8_t *)maps[regions[2].bar] + regions[2].offset;
  volatile uint8_t *device = (volatile uint8_t *)maps[regions[3].bar] + regions[3].offset;
  uint8_t device_config[257] = {0};
  size_t dn = regions[3].length < sizeof device_config ? regions[3].length : sizeof device_config;
  for (size_t i = 0; i < dn; i++)
    device_config[i] = device[i];
  if (hs_mount_tag(device_config, dn, &tag, &taglen)) {
    fprintf(stderr, "HOSTSHARE malformed virtio-9p device tag\n");
    goto done;
  }
  if (taglen != strlen(options.tag) || memcmp(tag, options.tag, taglen)) {
    fprintf(stderr, "HOSTSHARE mount tag mismatch: expected %s (device tag length %u)\n", options.tag,
            (unsigned)taglen);
    goto done;
  }
  if (a.split_backend) {
    if (split_reset_queue(&a) ||
        pci_device_read_cmd(bdf, &original) != PCI_ERR_OK)
      goto done;
    changed = 1;
    if (pci_device_write_cmd(h, original & ~4, &current) != PCI_ERR_OK || (current & 4) ||
        pci_device_read_cmd(bdf, &current) != PCI_ERR_OK || (current & 4))
      goto done;
    puts("HOSTSHARE SPLIT_INIT_FENCE status=0 queue_enable=0 bus_master=0");
  } else {
    a.common[20] = 0;
    for (int i = 0; a.common[20] && i < 100; i++)
      usleep(1000);
    if (a.common[20])
      goto done;
  }
  a.common[20] = 1;
  a.common[20] = 3;
  w32(a.common, 0);
  uint64_t offered = r32(a.common + 4);
  w32(a.common, 1);
  offered |= (uint64_t)r32(a.common + 4) << 32;
  if (hs_features(offered, &selected))
    goto done;
  w32(a.common + 8, 0);
  w32(a.common + 12, (uint32_t)selected);
  w32(a.common + 8, 1);
  w32(a.common + 12, (uint32_t)(selected >> 32));
  a.common[20] = 11;
  if (!(a.common[20] & 8))
    goto done;
  w16(a.common + 22, 0);
  if (r16(a.common + 24) < 8 || r16(a.common + 28))
    goto done;
  w16(a.common + 24, 8);
  if (!options.split) {
    a.dma = mmap(NULL, 16384, PROT_READ | PROT_WRITE | PROT_NOCACHE,
                 MAP_PRIVATE | MAP_ANON | MAP_PHYS, NOFD, 0);
    if (a.dma == MAP_FAILED || mem_offset(a.dma, NOFD, 16384, &a.physical, &contiguous) < 0 ||
        a.physical < 0 || contiguous < 16384)
      goto done;
  }
  memset(a.dma, 0, 16384);
  w64(a.common + 32, (uint64_t)a.physical);
  w64(a.common + 40, (uint64_t)a.physical + 128);
  w64(a.common + 48, (uint64_t)a.physical + 4096);
  uint64_t no = (uint64_t)r16(a.common + 30) * a.multiplier;
  if (no + 2 > regions[1].length || no % 2)
    goto done;
  a.doorbell = (volatile uint16_t *)(a.notify + no);
  if (!changed && pci_device_read_cmd(bdf, &original) != PCI_ERR_OK)
    goto done;
  changed = 1;
  if (pci_device_write_cmd(h, (a.split_backend ? original & ~4 : original) | 2, &current) != PCI_ERR_OK || !(current & 2))
    goto done;
  if (options.msix) {
    int_t idx = pci_device_find_capid(bdf, CAPID_MSIX);
    if (idx < 0) {
      puts("HOSTSHARE MSIX absent");
      goto done;
    }
    if ((error = pci_device_read_cap(bdf, &mcap, idx)) != PCI_ERR_OK)
      goto done;
    if ((error = cap_msix_set_nirq(h, mcap, 1)) != PCI_ERR_OK) {
      puts("HOSTSHARE MSIX set_nirq FAIL");
      goto done;
    }
    if ((error = pci_device_cfg_cap_enable(h, pci_reqType_e_UNSPECIFIED, mcap)) != PCI_ERR_OK) {
      puts("HOSTSHARE MSIX cap_enable FAIL");
      goto done;
    }
    menabled = 1;
    a.msix = 1;
    w16(a.common + 26, 0);
    if (r16(a.common + 26) != 0) {
      puts("HOSTSHARE MSIX queue vector rejected");
      goto done;
    }
  }
  pci_irq_t irq = -1;
  int_t ni = 1;
  if (pci_device_read_irq(h, &ni, &irq) != PCI_ERR_OK || ni != 1 || irq < 0)
    goto done;
  printf("HOSTSHARE IRQ api=%d config=%u\n", irq, config[0x3c]);
  if (options.pci_line)
    irq = config[0x3c];
  a.irq = irq;
  a.channel = ChannelCreate(0);
  if (a.channel < 0)
    goto done;
  a.connection = ConnectAttach(0, 0, a.channel, _NTO_SIDE_CHANNEL, 0);
  if (a.connection < 0)
    goto done;
  struct sigevent ev;
  SIGEV_PULSE_INIT(&ev, a.connection, 10, _PULSE_CODE_MINAVAIL + 1, 0);
  a.interrupt = InterruptAttachEvent(irq, &ev, _NTO_INTR_FLAGS_TRK_MSK);
  if (a.interrupt < 0) {
    perror("InterruptAttachEvent");
    goto done;
  }
  if (pci_device_write_cmd(h, (original | 6) & ~0x400, &current) != PCI_ERR_OK || (current & 6) != 6)
    goto done;
  w16(a.common + 28, 1);
  a.common[20] = 15;
  __sync_synchronize();
  printf("HOSTSHARE F1 READY tag=%s features=%llx irq=%d dma=%llx\n", options.tag,
         (unsigned long long)selected, irq, (unsigned long long)a.physical);
  if (options.split) {
    struct split_start_frame endpoint = {getpid(), split.channel};
    ssize_t sent = split_idle ? write(ready[1], &endpoint, sizeof endpoint)
                              : write(ready[1], "R", 1);
    if (sent == (ssize_t)(split_idle ? sizeof endpoint : 1)) {
      close(ready[1]);
      ready[1] = -1;
      rc = split_backend_loop(&a);
    }
    goto done;
  }
  memset(body, 0, sizeof body);
  le32(body, 4096);
  body[4] = 8;
  memcpy(body + 6, "9P2000.L", 8);
  if (exchange(&a, 100, HS_NOTAG, body, 14, 101, &frame) || get32(frame.body) != 4096)
    goto done;
  memset(body, 0, sizeof body);
  le32(body, 1);
  le32(body + 4, HS_NOFID);
  body[8] = 4;
  memcpy(body + 10, "root", 4); /* uname, empty aname, n_uname0 */
  if (exchange(&a, 104, 1, body, 20, 105, &frame))
    goto done;
  if (options.mount) {
    mount_pause_read = options.pause;
    rc = serve_mount(&a, options.drop, options.mountpoint, options.watch_config);
    goto done;
  }
  memset(body, 0, sizeof body);
  le32(body, 1);
  le32(body + 4, 2);
  body[8] = 1;
  body[10] = 9;
  memcpy(body + 12, "hello.txt", 9);
  if (exchange(&a, 110, 2, body, 21, 111, &frame) || frame.body_length != 15 || frame.body[0] != 1)
    goto done;
  memset(body, 0, sizeof body);
  le32(body, 2);
  if (exchange(&a, 12, 3, body, 8, 13, &frame))
    goto done;
  memset(body, 0, sizeof body);
  le32(body, 2);
  le32(body + 12, 256);
  if (exchange(&a, 116, 4, body, 16, 117, &frame))
    goto done;
  const char expected[] = "HostShare F0 public synthetic test only.\n";
  if (get32(frame.body) != sizeof expected - 1 || memcmp(frame.body + 4, expected, sizeof expected - 1))
    goto done;
  puts("HOSTSHARE F2 READONLY BYTE_EXACT PASS");
  le32(body, 2);
  if (exchange(&a, 120, 5, body, 4, 121, &frame))
    goto done;
  le32(body, 1);
  if (exchange(&a, 120, 6, body, 4, 121, &frame))
    goto done;
  rc = 0;
done:
  if (hs_worker_close(&rpc_worker))
    rc = 1;
  else if (options.stable_worker && rpc_worker.worker > 1)
    printf("HOSTSHARE R2 WORKERS_REAPED factory=%ld worker=%ld\n",
           (long)rpc_worker.factory, (long)rpc_worker.worker);
  if (a.common && !a.split_backend) {
    a.common[20] = 0;
    __sync_synchronize();
  }
  if (a.split_backend && a.common) {
    if (split_reset_queue(&a)) {
      puts("HOSTSHARE SPLIT_RESET_UNCONFIRMED retain DMA until VM stop");
      for (;;)
        pause();
    }
    puts("HOSTSHARE SPLIT_RESET status=0 queue_enable=0");
  }
  if (a.privileges_reduced) {
    uint8_t status = a.common ? a.common[20] : 255;
    uint16_t enabled = a.common ? r16(a.common + 28) : 1;
    printf("HOSTSHARE REDUCED_RESET status=%u queue_enable=%u PCI_BACKEND_SKIPPED\n", status, enabled);
    if (status || enabled) {
      puts("HOSTSHARE reset unconfirmed; retain DMA until VM stop");
      for (;;)
        pause();
    }
  }
  if (changed && !a.privileges_reduced) {
    if (pci_device_write_cmd(h, original & ~4, &current) != PCI_ERR_OK || (current & 4) ||
        (a.split_backend && (pci_device_read_cmd(bdf, &current) != PCI_ERR_OK || (current & 4)))) {
      puts("HOSTSHARE cannot quiesce; retain DMA until VM stop");
      for (;;)
        pause();
    }
  }
  if (changed && a.split_backend)
    puts("HOSTSHARE SPLIT_PCI bus_master=0");
  if (a.interrupt >= 0 && InterruptDetach(a.interrupt) < 0 && a.split_backend) {
    puts("HOSTSHARE SPLIT_IRQ_DETACH_FAILED retain DMA until VM stop");
    for (;;)
      pause();
  }
  if (a.interrupt >= 0 && a.split_backend)
    puts("HOSTSHARE SPLIT_IRQ detached");
  if (menabled && !a.privileges_reduced &&
      pci_device_cfg_cap_disable(h, pci_reqType_e_UNSPECIFIED, mcap) != PCI_ERR_OK && a.split_backend)
    rc = 1;
  if (mcap)
    free(mcap);
  if (a.connection >= 0)
    ConnectDetach(a.connection);
  if (a.channel >= 0)
    ChannelDestroy(a.channel);
  if (a.dma != MAP_FAILED) {
    if (munmap(a.dma, 16384) && options.stable_worker)
      rc = 1;
    else if (options.stable_worker)
      puts("HOSTSHARE R2 DMA_UNMAPPED");
  }
  for (int i = 0; i < 6; i++)
    if (maps[i])
      munmap(maps[i], maplen[i]);
  if (h && !a.privileges_reduced) {
    if (changed)
      pci_device_write_cmd(h, a.split_backend ? original & ~4 : original, NULL);
    if (pci_device_detach(h) != PCI_ERR_OK && options.stable_worker)
      rc = 1;
    else if (options.stable_worker)
      puts("HOSTSHARE R2 PCI_DETACHED");
  }
  ThreadCtl(_NTO_TCTL_IO_LEVEL, (void *)(uintptr_t)_NTO_IO_LEVEL_NONE);
  if (ready[0] >= 0)
    close(ready[0]);
  int frontend_releasable = 0;
  if (ready[1] >= 0) {
    if (!split_idle && split.frontend > 0 && write(ready[1], "S", 1) == 1)
      frontend_releasable = 1;
    close(ready[1]);
  }
  if (split.shutdown_rcvid >= 0) {
    if (MsgReply(split.shutdown_rcvid, 0, NULL, 0) == 0)
      frontend_releasable = 1;
    else
      rc = 1;
  }
  if (split.channel >= 0)
    ChannelDestroy(split.channel);
  if (!split_idle && split.frontend > 0 && frontend_releasable) {
    int status;
    pid_t reaped;
    do {
      reaped = waitpid(split.frontend, &status, 0);
    } while (reaped < 0 && errno == EINTR);
    if (reaped != split.frontend || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
      rc = 1;
  }
  printf("HOSTSHARE NATIVE RC=%d pci=%s errno=%d\n", rc, pci_strerror(error), errno);
  return rc;
}
