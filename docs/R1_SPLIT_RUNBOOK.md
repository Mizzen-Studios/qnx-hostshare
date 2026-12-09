# HostShare R1: split mount and normal detach

> Historical recipes below are frozen in this checkout; only the [guarded stock R2 route](R2_PAYLOAD_GATE.md) can be admitted after coordinated cutover.

**Target PASS (2026-12-08).** The [sanitized target receipt](acceptance/hostshare-r1-20261208/target-pass.json)
records one stock QNX boot with the hash-bound retained ELF under an explicit
target-only exception. Split mount, privilege and DMA identity, the independent
1 MiB checksum, conformance, and normal frontend TERM detach all passed. QEMU
exited 0 and was reaped; stock images were unchanged, the pending SDK queue was
empty and the canonical lease was released. No crash, respawn, remount, or
active-DMA kill was tested. The earlier builder shutdown and launcher failures
remain failures; this run did not rebuild the ELF.

## 2026-12-08 builder attempt: FAIL, target blocked

The [sanitized builder receipt](acceptance/hostshare-r1-20261208/builder-failure.json)
records compiler exit 0 and a failed clean shutdown. Guest serial showed
shutdown in progress; `apport.service` and `snapd.service` stopped, but
`finalrd.service` was still stopping at 70 seconds against a displayed 91-second
deadline. The 75-second host deadline cut that wait short. The scope fallback
reaped the VM, but owner exit 143 and the missing QEMU exit receipt prevent a
clean-shutdown pass. The buffered stop log was empty; no clean QMP poweroff was
captured. This does not establish why the guest service took so long or that
waiting longer would have succeeded.

Host-only review matched the complete staged archive, manifest source hashes
and Makefile, ELF and SDK receipt digests. The SDK/compiler hashes were recorded
by the builder, not independently recomputed on the host. No ELF was executed.
These checks do not cure the failed shutdown gate.

One new builder attempt requires explicit owner/coordinator approval and an
EDU lease handoff. Review a bounded graceful wait with margin beyond the guest's
observed stop deadline, with the QMP command response and shutdown events logged
durably as they arrive. Require guest-initiated shutdown evidence and independently
recorded QEMU and owner exits of 0. A QMP quit or scope termination is cleanup
only, never a pass. Preserve the same resource limits and use a clean checkout
at the exact admitted SHA (not the receipt commit), or obtain a new source pin.
The later [target preflight failure receipt](acceptance/hostshare-r1-20261208/target-preflight-failure.json)
records a target-only coordinator exception for the retained ELF despite the
failed builder shutdown. The direct launcher exited 126 because the script
was not executable; the capped runner did not start and no target boot was
used. Keep both receipts as failures. The exception is not a builder pass or
permission to launch while CANopy is the only admitted lease owner.

## After the coordinator admits the pinned SHA and builder

From the clean checkout, stage tracked source into a fresh private directory
on the existing SDK builder's shared drive. Its host directory must be new;
use the corresponding guest path under `/mnt/host`.

```sh
test "$(git rev-parse HEAD)" = "${HS_R1_ADMITTED_SHA:?}"
test -z "$(git status --porcelain)"
mkdir "$STAGE"
git archive "$HS_R1_ADMITTED_SHA" | tar -xf - -C "$STAGE"
printf '%s\n' "$HS_R1_ADMITTED_SHA" > "$STAGE/R1_SOURCE_SHA"
```

Run this command **inside** the existing licensed Linux SDK builder via its
admitted owner (not in the QNX target or on the Gateway):

```sh
HS_R1_ADMITTED_SHA="$ADMITTED_SHA" HS_R1_SDK_OWNER=admitted-builder \
  bash "${GUEST_STAGE}/tools/build-split-r1.sh" "$GUEST_STAGE" "$GUEST_OUT"
```

The owner must hold `/home/ubuntu/qnx-host/native-test.lock` through builder
shutdown/reap. Use its existing capped 1 vCPU, 1024 MiB guest, CPU 100%, nice 15,
TCG 256 MiB, 2 GiB cgroup, zero swap and 64 MiB reserve; no SDK install,
login, image rebuild, or network. Verify the caps and preserve the builder
receipt before using the ELF. If compile fails, do not boot the target.

## After separate target admission and builder reap

Set `HS_ELF` to the builder's `qnx_hostshare`, `HS_BUILD_MANIFEST` to its
`build.json` (with adjacent `sdk-provenance.txt`), and `HS_IFS`/`HS_DISK` to the
existing untouched stock pair. Host verification matched these exact pins:

```json
{
  "ifs.bin": "68bbe1b49a9b723c09d152773ee323ec6ab576eb29de933bfe3f08fdae21c753",
  "disk-qemu": "0aee00c281f8eeb5b02c66555ed9517e317bb1503002a19dbf2b0155de336532"
}
```

Save the pin JSON in a private local file. For the retained ELF, run from a
clean detached checkout of `a8043d47bd6cf936921ede658a928600c935c99e`, set
`ADMITTED_SHA` to that same SHA, and rehash the ELF, build manifest, and SDK
provenance against the target preflight receipt before launch. Do not check out
this documentation fix in place of the build source: the runner requires HEAD,
the admitted SHA, and the manifest source SHA to match. The launcher and harness
pins do not change; explicit `sh` reads the existing mode-100644 wrapper.

After a coordinator handoff and explicit target authorization, run once from
that checkout with absolute artifact and pin paths:

```sh
HS_SERVICE_RECEIPT="${HS_SERVICE_RECEIPT:?Choose a fresh private receipt path}" \
HS_LOCK=/home/ubuntu/qnx-host/native-test.lock \
HS_R1_ADMITTED_SHA="$ADMITTED_SHA" \
HS_ELF="$ELF" HS_BUILD_MANIFEST="$MANIFEST" HS_IFS="$IFS_IMAGE" HS_DISK="$DISK_IMAGE" \
  sh tools/run-native-suite.sh --split-r1 --image-kind stock --stock-pin "$PIN" \
  --run-id hostshare-r1 --tag f0test --mountpoint /mnt/host --conformance
```

Target cap: 512 MiB guest, 1 vCPU, same 2 GiB host scope, swap 0 and 64 MiB
reserve. It uses a snapshot disk and no NIC; refuses foreign QEMU, pending
SDK jobs, unpinned artifacts and dirty source. After byte-exact ELF transfer,
it starts the split mount directly (no preceding PCI probe), checks the
frontend/backend IDs, privileges and matching contiguous DMA extent, then
compares the full 1 MiB guest checksum to host `cksum` and runs the conformance
oracle. Once PIDs are validated, the runner attempts normal frontend TERM even
if a client gate fails. PASS requires both PIDs and the mount path gone, reset
and IRQ/PCI teardown markers, unchanged base images, and QEMU stopped/reaped.
Do not retry R1 or delete its receipt directory without coordinator review.

Retain private builder/serial artifacts locally. For an admitted target launch,
the allowlisted `receipt-sanitized.json` records digest bindings, gate outcomes,
caps and reap status, without payloads, local paths or raw logs. Preserve a
separate sanitized failure note if preflight fails before launch.

For detached launch and completion/reap checks, see [Serial staging](SERIAL_STAGING.md).
