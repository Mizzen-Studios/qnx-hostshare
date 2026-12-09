# HostShare R2 stock target — FAIL / INCOMPLETE

**Scope:** between-request RPC worker replacement, with the PCI/IRQ/DMA owner kept alive.

**Exclusions:** transport-owner death, mid-request replay, and IRQ/MSI-X release after owner death. F2 was not requested.

## What the evidence establishes

One stock QNX target boot occurred on 2026-12-08 and consumed the final authorized target slot. No retry or new SDK/QEMU run was performed to recover this receipt. The start metadata binds this attempt to runner/source commit `f8b3037af6aeeed769e9975575ed17c08df08776` and the following recorded SHA-256 pins (not post-run validation):

| Artifact | SHA-256 |
| --- | --- |
| Stock IFS | `68bbe1b49a9b723c09d152773ee323ec6ab576eb29de933bfe3f08fdae21c753` |
| Stock disk | `0aee00c281f8eeb5b02c66555ed9517e317bb1503002a19dbf2b0155de336532` |
| HostShare ELF | `cc4368a973755a67013c128a4a71c456ed5cf589f0fd5e8d0efdeea88c289953` |
| Build manifest | `8876cdff101eb3c6ba5814b90d17ca102f1468d082b34db0746b4b3a536a8c08` |

The QNX 8.0.0 x86_64 serial shell reached the standalone `HS_PREPARED` marker. The runner then began staging the ELF in 64-byte chunks. The recovered log contains 869 replies with a single exact matching acknowledgment for each sequence, including initialization at sequence 0. The last acknowledged data chunk was sequence **868**, cumulative offset **55,552 bytes**. The complete wire command for sequence 869 (offset 55,616) was logged as written, but neither a standalone matching acknowledgment nor a reply record is present. These acknowledgments are not an exact byte readback.

There is no transfer terminal event, guest `od` readback, or evidence that the ELF was made executable or started. Split mount and owner identity, idle replacement and ring equality, same-FD continuation and full checksum, conformance and unchanged corpus, and cooperative TERM teardown were not reached in the recorded run. Host CI is not native acceptance.

## Interruption and cleanup

The user service-manager journal records the capped runner scope starting at 23:07:05 UTC and reports its CPU accounting at 23:11:37 UTC. No runner exit status, native terminal receipt, or confirmed clean QEMU reap was recovered. The supervising automation recorded a provider authentication failure and an outstanding exec call without a result. That explains the missing automation result; it does **not** establish why the runner stopped during transfer. The runner's termination cause and post-run stock image integrity remain unverified.

At 01:11:21 UTC on 2026-12-09, a nonblocking exclusive probe acquired the canonical native lease, observed no QEMU processes or pending SDK queue scripts, then released the lease. This is a later census, not evidence of clean shutdown.

Private evidence was not published. For correlation only, the SHA-256 of the retained 4,902,008-byte serial event log is `fd4bf454909e6e7ea8980bc7629d44b2be8654e398c6952f0d8a54821f875ba6`.
