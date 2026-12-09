# HostShare R2 extra stock target — FAIL / INCOMPLETE

**Scope:** between-request RPC worker replacement, with the PCI/IRQ/DMA owner kept alive.

**Exclusions:** transport-owner death, mid-request replay, and IRQ/MSI-X release after owner death. F2 was not requested and is not ready for this lane. R1 is unchanged.

The extra approval was used for **one stock boot** and no SDK launch. **No authorized stock boots remain.** This is a separate attempt from the [prior interrupted target](../hostshare-r2-20261208/RESULT.md), whose result is unchanged.

Runner `0a4497859271e3a91001291bb1113088d8b84617` had [exact-commit host CI](https://github.com/Mizzen-Studios/qnx-hostshare/actions/runs/48204939871). Runner and retained build `f8b3037af6aeeed769e9975575ed17c08df08776` agreed on the full tracked build-input inventory and bytes. The manifest, retained ELF, provenance and pinned stock inputs validated independently. A detached host-only fault rehearsal retained a fixture lease across 498 checks after the service main process was killed, then proved cgroup removal and reacquired the lease. The retained 92,880-byte ELF passed the 86.156s host pipe rehearsal with 486 ACKs; that rehearsal used a shorter path than the guest runner.

The stock guest reached the prepared serial shell. The 896-byte line probe and file initialization returned the exact ACKs. The host then rejected the first 192-byte append before sending it: the production UUID-length destination made the first command 906 wire bytes, over the 896-byte limit. Zero payload bytes were acknowledged. There was no guest `od` byte verification, ELF execution, mount, worker replacement, same-FD continuation, checksum, conformance or cooperative TERM proof. This was a deterministic host-side command-length failure, not an observed guest write failure or timeout.

The runner stopped and reaped its QEMU (exit 0); IFS and disk SHA-256 values matched before and after. The detached service exited 1, its captured cgroup was removed, and collection then cleared the stored lease FD. At 01:30:29 UTC the independent reaper reacquired and released the canonical lease with no QEMU or pending SDK job observed. Peak cgroup memory was 292,241,408 bytes with no max/OOM events. Limits were 2 GiB RAM, no swap, one CPU quota, nice 15, 512 MiB/one guest vCPU, no NIC, and a 30-minute service cap plus 10s failure-only stop grace.

The [sanitized receipt](receipt.json) records the pins and teardown. No SDK artifacts, guest images or raw logs are included.

## Host-only correction after the failed boot

The stager now calculates the chunk size from destination length and worst-case counter width before probing or writing. It keeps the 896-byte wire cap, exact per-write ACKs, full byte readback, and no retry. A Linux pipe rehearsal used the production destination grammar (mapped to an equally long private host path), the runner's callbacks and the retained ELF: 188 bytes per full chunk, 497 ACKs, and 92,880 exact bytes in 87.769s. The regression also covers a maximum-length destination and a 256 KiB payload. This corrects the host-side failure; there has been **no further QNX boot** and no native acceptance.
