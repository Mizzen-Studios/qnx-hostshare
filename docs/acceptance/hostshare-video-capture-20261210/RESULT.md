# HostShare video capture — 10 Dec 2026

One guarded stock boot, approved on 10 Dec 2026 specifically for recording.
[Watch the recording](https://youtu.be/MP3KsEEMqiU) · [Sanitized JSON](receipt-sanitized.json)

**PASS — F2 watcher.** Five paced changes matched the host readback. The quiet window was 31.638 seconds after final arm (not reload latency). A second watcher was refused; reuse passed after close and disconnect. Full guest OS shutdown was not independently established.

QEMU exited 0 and was reaped; detached service subtree was removed.

## Pinned SHA-256 values

- IFS: `68bbe1b49a9b723c09d152773ee323ec6ab576eb29de933bfe3f08fdae21c753`
- Stock disk: `0aee00c281f8eeb5b02c66555ed9517e317bb1503002a19dbf2b0155de336532`
- HostShare ELF: `969ade16cf89e632f1da6afc1c0794df2c4bcac241bf4576c65de807ea455a4e`

## Recorded evidence

POSIX `cksum`: baseline from the pinned fixture; edits from the host file readback.

| Revision | Host = guest CRC | Bytes |
|---|---:|---:|
| Baseline | 2294688021 | 28 |
| 1 | 4172024877 | 29 |
| 2 | 1740012420 | 30 |
| 3 | 2632020538 | 31 |
| 4 | 3680459573 | 32 |
| 5 | 2433889750 | 33 |
