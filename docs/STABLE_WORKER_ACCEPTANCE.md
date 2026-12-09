# R2 acceptance runbook — stock target FAIL / INCOMPLETE

Scope: **between-request RPC worker replacement, with the PCI/IRQ/DMA owner kept alive**.
This excludes transport-owner death, mid-request replay, and IRQ/MSI-X release
after owner death. This is not the historical broad R2 pass. R1 and its
receipts and default invocation stay unchanged. Both authorized attempts were consumed. See the [prior interrupted target](acceptance/hostshare-r2-20261208/RESULT.md)
and [extra target staging failure](acceptance/hostshare-r2-20261209/RESULT.md).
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

1. **Independent runner and build pins.** Require a separate decision on the
   clean exact runner commit and retained build source commit. They may differ
   only where build inputs don't: require the same tracked and working
   Makefile and full core/native C/header inventory and bytes. Verify the
   unchanged retained manifest and ELF against independent SHA-256 pins and
   verify the bound SDK provenance (build commit, compiler/SDK digests, exact
   command and Makefile). Stage the verified in-memory ELF bytes, never
   rewrite or relabel the manifest. No new builder job is implied.
2. **Target preflight.** Require separate target authorization and explicit
   stock IFS/disk pins. No foreign QEMU or pending SDK jobs. The user manager
   must support a preserved FD store (systemd 254+); it must confirm custody
   of the same locked open file description before guest spawn. Reconcile
   only after terminal and captured-cgroup emptiness proof. Keep the
   1-vCPU/512-MiB stock snapshot, no NIC, 100% CPU, nice 15, 256-MiB TCG
   buffer, 2-GiB cgroup, no swap, and 64-MiB reserve.
3. **Deadlines and native evidence.** Preflight gets at most 90s, boot and
   shell preparation 180s, staging/od and chmod 900s, and all acceptance
   calls share 550s (individual limits are ceilings, not additive). Do not
   start a late command past the phase/work ceiling. Reserve up to 40s
   for guest reader/TERM cleanup and 40s for host stop/reap and receipts,
   within the 1800s service runtime. The separate manager stop grace is a
   failure backstop, not extra native test time. Require all native gates
   above plus a clean VM reap and unchanged stock images. Preserve failed
   evidence; do not retry automatically.
4. **F2 not included.** This standalone R2 runner rejects `--with-f2`.
   No config fixture or watcher is involved.

Only after target authorization, from a clean checkout of the admitted SHA:

```sh
HS_SERVICE_RECEIPT="${HS_SERVICE_RECEIPT:?Choose a fresh private receipt path}" \
HS_STABLE_ADMITTED_SHA="$RUNNER_SHA" HS_STABLE_BUILD_SHA="$BUILD_SHA" \
HS_STABLE_MANIFEST_SHA256="$MANIFEST_SHA256" HS_STABLE_ELF_SHA256="$ELF_SHA256" \
HS_ELF="$ELF" HS_BUILD_MANIFEST="$MANIFEST" HS_IFS="$IFS_IMAGE" HS_DISK="$DISK_IMAGE" \
  sh tools/run-native-suite.sh --stable-worker --image-kind stock --stock-pin "$PIN" \
  --run-id hostshare-r2 --tag f0test --mountpoint /mnt/host --conformance
```

The fixed lane name is not a filesystem slot. A fresh service UUID scopes
the host receipt, export corpus, raw serial and guest scratch; the original
failed attempt remains in place. Never reuse a service receipt.

Host rehearsal uses scripted serial replies and a real local POSIX checksum,
portable reader and exact-od parser checks. It does **not** establish native
timing, target behavior or an admission decision. The allowlisted sanitized
receipt preserves scope, exclusions and gate results; raw private serial
and payload bytes are never published. The interrupted target did not reach
the stable-worker native acceptance checks.

For detached launch and completion/reap checks, see [Serial staging](SERIAL_STAGING.md).
