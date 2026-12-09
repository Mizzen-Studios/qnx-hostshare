# R2 stock payload gate (host only)

**Scope:** between-request RPC worker replacement, with the PCI/IRQ/DMA owner kept alive.

**Excluded:** transport-owner death, mid-request replay, and IRQ/MSI-X release after owner death. F2 is not ready in this runner: it explicitly denies `--with-f2` on the stable-worker route. No F2 claim or bundled attempt. R1 remains unchanged.

Run `python3 tools/rehearse-staging.py RETAINED_ELF EXPECTED_SHA256 NEW_RECEIPT_DIR`.
The host PTY uses the production callbacks, complete retained 92,880-byte
ELF and production UUID-length destination (mapped to a private path of
identical length only after command construction). Require VERIFIED, digest
equal to the pinned retained manifest, 188-byte chunks, 497 ACKs including
the probe and init, 498 independently seen complete echoes including
readback, and a maximum of 896 bytes. Require exact actual file-byte
readback, independently checked file hash, reaped shell and absent staging
directory. A Linux PTY pass is not a QNX pass.

Before a separately admitted stock attempt, pin runner/stager bytes and
clean exact-commit CI against this receipt; validate manifest, SDK
provenance, full build-input inventory and both immutable stock pins.
Require verified shared-guard custody/reap, known phase deadlines and
teardown reserve; no fallback on ambiguity. A target pass still requires
same-boot exact readback before execution, same-FD continuation and checksum,
ordered owned worker replacement without changing transport owner,
conformance and cooperative TERM proof, and durable reaped/lease-release
receipts. Do not amend or merge prior incurred boot receipts.

## Shared-guard adapter (source ready; production cutover not authorized here)

The only enabled launcher in this checkout is stock R2. The detached bounded
service directly execs the shared guard (no FD store); the guard directly
supervises the worker and its QEMU child. CPUQuota=100%, MemoryMax=2G,
MemorySwapMax=0 and Nice=15 enclose the entire tree. The guard deadline is
1800s; the original phase deadlines and teardown reserves are measured from
service start. The outer runtime cap is 1810s to leave time for the guard's
bounded reap. No SDK dispatch and no fallback to raw flock. The worker
requires live ancestry at entry and again immediately before QEMU spawn.
Missing queues, pending scripts and unreconciled running markers refuse.
A raw lock probe or a clean process census cannot authorize this route.

After coordinated cutover **and separate target admission**, use a clean
exact admitted checkout; set the absolute retained artifact paths in
`HS_ELF`, `HS_BUILD_MANIFEST`, `HS_IFS`, `HS_DISK`, plus the admitted and
build commits (`HS_STABLE_ADMITTED_SHA`, `HS_STABLE_BUILD_SHA`) and manifest
and ELF digests (`HS_STABLE_MANIFEST_SHA256`, `HS_STABLE_ELF_SHA256`). Set
`HS_SERVICE_RECEIPT` to a fresh private workspace-local directory and
`HS_RECEIPT_BASE` to a private workspace-local native receipt base.

```sh
unset HS_LOCK HS_PARENT_LEASE_PID
sh tools/run-native-suite.sh --stable-worker --image-kind stock \
    --stock-pin "$PIN" --run-id hostshare-r2 --tag f0test \
    --mountpoint /mnt/host --conformance
python3 tools/bounded_runner.py collect "$HS_SERVICE_RECEIPT" --wait 1845
python3 tools/verify-r2-custody.py "$HS_SERVICE_RECEIPT"
```

Submission is not a pass. Retain the service start/terminal/reap metadata,
private guard log and attempt binding, shared durable guard verdict and
native receipts. Verify all three terminal receipts; do not resubmit on
unconfirmed dispatch, timeout, or lost custody. R1 evidence is unchanged;
legacy R1 and other raw native/SDK launch and enqueue paths are frozen in
this checkout. Older worktrees, host `guestctl*.py`, copied controllers
and standalone wrappers, operator/scheduled routes and persistent queue
material remain a coordinated deployment concern, not covered by this change.

Host-only rehearsal (requires user systemd and cgroup v2): extract
`tools/qnx_host_guard.py` from CANopy guard contract commit `f9c83ca` and
run `python3 tools/rehearse-r2-guard.py GUARD_SOURCE NEW_FIXTURE_DIR`. It uses
a disposable inode/journal, caps the inert guarded tree, rejects a contender
and copied token, proves ordinary release, then kills the fixture guardian
and checks that raw lock freedom does not permit a new guarded dispatch.
