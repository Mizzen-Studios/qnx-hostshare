# R2 acceptance runbook — stock target FAIL / INCOMPLETE

Scope: **between-request RPC worker replacement, with the PCI/IRQ/DMA owner kept alive**.
This excludes transport-owner death, mid-request replay, and IRQ/MSI-X release
after owner death. This is not the historical broad R2 pass. R1 and its
receipts and default invocation stay unchanged. The final authorized stock
target boot was consumed; see the [interrupted target receipt](acceptance/hostshare-r2-20261208/RESULT.md).
The procedure below is retained for reference, not authorization for a retry.

The capped `tools/run-native-suite.sh` now dispatches the harness via
`--stable-worker`, without a PCI probe, R1 retry, diagnostic kill lane, or
boot hook. The runner requires a fresh private guest scratch directory and
uses the existing 1 MiB + conformance corpus. Keep all other mount clients
and external signals out of the parked interval. If startup identity cannot
be proved, do not signal a guessed PID; the outer runner reaps its owned VM.

1. Start the opt-in line-IRQ stable-worker mount. Verify both split frontend
   and owner identities and obtain the factory and initial worker IDs.
2. Open the 1 MiB fixture once; verify the prefix POSIX CRC and real
   SEEK_CUR offset 524293. Wait for a fresh private grant outside the mount.
3. Send USR1 to the owner job only. Require the same owner/factory, the
   factory's exact SIGKILL reap of its old child, a distinct replacement PID,
   epoch 2 with unchanged session generation 1, and equal submitted/available/
   used/consumed ring indexes at the owner dispatch boundary. Only then grant
   the reader. No external worker signal and no active request deliberately
   in flight. One controlled replacement, not a fault campaign.
4. Check the same reader PID/FD, resumed and final offsets, EOF, and independent
   full-file CRC. Run a separate guest checksum client against independently
   computed host POSIX cksum, then conformance (including byte readbacks) and
   verify the host corpus stayed unchanged.
5. TERM the validated frontend while the owner is alive. Require namespace
   detach, clean wait and dead frontend/owner, exact factory/current-worker
   reap, confirmed queue reset and bus-master clear, and normal IRQ, DMA and
   PCI detach. Recheck the final log for unchanged replacement evidence.

## Remaining gates before the single target boot

1. **Coordinator admission and clean SDK build.** The exact new runner/source
   commit needs separate builder and target decisions; do not reuse the R1
   retained ELF or its exception. Stage the exact tracked archive and verify
   source/Makefile bindings. The existing `tools/build-split-r1.sh` can build
   the same `make qnx QCC=qcc` target from the newly admitted SHA: its
   `R1_SOURCE_SHA`, `HS_R1_ADMITTED_SHA` and `HS_R1_SDK_OWNER` are staging
   contract names, not authorization to retry the R1 target. Follow the
   builder resource and canonical EDU lease gates in the R1 runbook. Verify
   qcc x86_64 compile/link (including PCI, socket, QNX dispatch and resource
   manager APIs), SDK/compiler and Makefile provenance, and independent ELF
   and manifest hashes. Require guest-initiated shutdown and QEMU/owner
   exits 0 before releasing the builder lease; extend the approved graceful
   budget beyond the observed guest finalrd timeout, retain QMP evidence.
2. **Target preflight.** Require a separate coordinator grant for the exact
   SHA, ELF and manifest digests and explicit stock IFS/disk pins. No foreign
   QEMU, no queued SDK job, and the canonical lock held through reap. Use
   the existing 1-vCPU/512-MiB stock snapshot with no NIC, 100% CPU, nice 15,
   256-MiB TCG buffer, 2-GiB cgroup, no swap, and 64-MiB reserve. Do not use
   Python optimization or invoke the Python launcher outside its detached capped service.
3. **QNX evidence.** Confirm shell job/PID and signal semantics, actual
   serial od, split privilege/DMA/line IRQ identity, owner dispatch without
   an active request, exact old-worker reap and ring equality, the actual
   same open FD/offset/EOF and independent checksum, conformance, and
   ordered normal TERM teardown with owner still alive during teardown.
   VM reap and unchanged stock images are mandatory. Preserve failed
   evidence; do not retry automatically.
4. **F2 decision by Thu Dec 10 18:00 UK (18:00 UTC).** Include F2 only if
   separately reviewed and ready by the deadline. Review the receive-timeout
   wakeups, notify registration/trigger, per-open OCB/close cleanup,
   acknowledgement, and 9p metadata on in-place host writes. Native
   acceptance still requires five reloads with matching independently
   calculated CRC/length, six observed arms, closed watcher and a measured
   30-second quiet interval. If not ready, omit `--with-f2` and the extra
   admission variable. No config fixture or watcher is involved in that mode.

Only after target authorization, from a clean checkout of the admitted SHA:

```sh
HS_SERVICE_RECEIPT="${HS_SERVICE_RECEIPT:?Choose a fresh private receipt path}" \
HS_STABLE_ADMITTED_SHA="$ADMITTED_SHA" \
HS_STABLE_MANIFEST_SHA256="$MANIFEST_SHA256" HS_STABLE_ELF_SHA256="$ELF_SHA256" \
HS_ELF="$ELF" HS_BUILD_MANIFEST="$MANIFEST" HS_IFS="$IFS_IMAGE" HS_DISK="$DISK_IMAGE" \
  sh tools/run-native-suite.sh --stable-worker --image-kind stock --stock-pin "$PIN" \
  --run-id hostshare-r2 --tag f0test --mountpoint /mnt/host --conformance
```

For the separately approved combined run, set `HS_F2_READY_SHA` to the same
admitted SHA and add `--with-f2`; this binding records the operator's
deadline decision, it does not infer readiness from clock time. After the
base checks, edits are made through the existing host inode, and the driver
requires each matching reload and next arm before writing again. The final
receipt includes monotonic observations; the sample must also exit cleanly.
Combined failure is not a combined pass and does not permit a second boot.

Host rehearsal uses scripted serial replies and a real local POSIX checksum,
portable reader and exact-od parser checks. It does **not** establish native
timing, target behavior or an admission decision. The allowlisted sanitized
receipt preserves scope, exclusions and gate results; raw private serial
and payload bytes are never published. The interrupted target did not reach
the stable-worker native acceptance checks.

For detached launch and completion/reap checks, see [Serial staging](SERIAL_STAGING.md).
