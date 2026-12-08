# F1 recovery gate — not native acceptance

Keep the QNX resource manager and its open-control blocks alive while replacing
the queue service. The frontend owns logical paths, client offsets, connection
epoch and the DMA backing lifetime. The privileged backend owns PCI, interrupt
handling and queue submission; use synchronous MsgSend for the depth-one design.

1. Save operation, epoch, path and offset before sending. The backend emits
   RPC_INFLIGHT after staging the request and immediately before publishing
   the descriptor. Correlate the marker with submission and kill evidence;
   the marker alone does not prove a kill happened during active DMA.
2. On backend death discard any response from its epoch. Keep DMA mapped and
   do not recycle queue memory until the replacement confirms a device reset.
   Version/attach again, rewalk and reopen the logical path, then retry the
   saved read. Only a matching reply may advance the offset, once.
3. If reset or reattachment is not confirmed, do not claim mid-RPC recovery.
   If exclusive PCI cannot be reacquired without clearing or touching DMA,
   investigate supported ownership or retain PCI and DMA in the frontend.
   Scope fallback acceptance to between RPCs unless native evidence proves more.

R1 must establish allocation lifetime, privilege/attachment behaviour, reset
confirmation and detach before expanding the claim. R2: match independent 1 MiB
checksums plus conformance after at least 20 randomized backend kills (50–500 ms),
at least five verified during RPC, zero client read errors and at least 20 PID/
generation changes. Measure frontend-death errno separately; do not assume it.
Require TERM detach and process/path cleanup; retain sanitized failed receipts.

## Host implementation checkpoint

The depth-one controller in `core/backend_ipc.[ch]` distinguishes a
pre-send observation from loss of an issued request. A transport or liveness
error does not establish an authoritative reap. Following a reap the controller
fences the link, requires a separate quiescence gate, then requires a staged
replacement with VERSION/ATTACH complete. Only then does it publish the new
generation and negotiated IPC serial. It reopens regular files by path, checks
qid.path, and copies bytes and advances offset only after validating a matching
reply. This checks object identity, not a snapshot of mutable file contents.
There is at most one transition per read. Mid-RPC replay is opt-in and only
enabled by the host test fixture.

`make host-check` uses Unix seqpacket IPC and forked workers. It kills and
reaps 20 workers after request receipt, negotiates VERSION/ATTACH, rewalks and
reopens over the replacement wire session, and reconstructs 1 MiB byte-for-byte.
It also exercises a pre-send death with mid-RPC replay disabled, disabled
in-flight replay, failed reset/attach, invalid attach serial, exhausted epoch,
second death, ambiguous transport loss, stale epoch/serial/tag, and changed
object identity. The quiescence callback is synthetic. These are not QNX,
MsgSend, PCI, IRQ, or DMA tests.

## Linux host supervisor prerequisite

`core/host_supervisor.[ch]` is a Linux-only implementation of the ownership and
admission sequence, run by `make host-check` and not linked by `make qnx`.
A single-threaded, dedicated owner forks and waits for the exact worker PID.
An unrelated child, transport loss, or `ECHILD` cannot authorize a replacement.
The owner retains a locked shared mapping for its lifetime, including while
neither worker nor frontend uses it. There is no release or retry API on
fence. This mapping models retention: Linux `mlock` is **not** a physical DMA
pin, and its address is not a DMA address.

After the exact terminal reap, the old endpoint is closed. A trusted
owner-side probe must prove the original device and extent, exclusive access,
old IRQ cleanup, reset and queue-disabled readback, and bus mastering off
before any candidate worker gets to use the ring. The host fixtures inject
these observations; the suite does not probe real hardware. Every worker gets
a fresh unnamed seqpacket socketpair with opposite endpoints closed.
GO/READY checks the intended PID/UID/GID using kernel credentials on each
message, plus generation and exact frame size. This assumes stable local
credentials and no adversary with privilege to override kernel credentials.
READY is not reset or attachment proof: the owner publishes generation only
after its own VERSION/ATTACH validation and a final exact-child check. The
host fixture uses synthetic, credential-checked VERSION/ATTACH opcodes; actual
9P VERSION/ATTACH remains covered by the separate host recovery fixture above.

The supervisor tests distinguish frontend/worker exit, preserve the shared
mapping across replacement, reject a same-UID process using an inherited
worker endpoint, reject stale or oversized packets and failed VERSION/ATTACH,
and test each missing quiescence check and mismatched PCI or DMA extent. They
also force lost reap ownership and verify terminal fencing. They perform no
native respawn or in-flight replay.

## Native split candidate and R1 admission gate

See the [R1 operator runbook](R1_SPLIT_RUNBOOK.md) for the pinned build and target commands.

`--mount-split` is opt-in; the default mount is unchanged. The privileged
backend and forked frontend both hold the shared physical allocation. Only
the backend maps PCI BARs and manages the queue/IRQ. The frontend checks
physical address/extent before dropping privileges, makes its mapping read
only, and stores path/fid/generation/qid on each open. IPC uses an unnamed
channel with a local sender PID check. The backend logs RPC_INFLIGHT before
publishing the available index. Normal detach acknowledges the frontend
only after reset readback, bus-master disable, and IRQ detach. Without
acknowledgment the frontend parks to retain its mapping. This does not
protect against simultaneous loss of both owners.

The original R1 candidate wired VERSION/ATTACH and regular-file reopen,
without native respawn. The current source also refuses sends after a detected
parent change and fences on the first lost/malformed transport result. Neither
condition is authoritative reaping. The QNX path has no registered probe,
quiescence or attach callbacks, and does not retry a lost RPC. The split adapter
now requires status and queue-0 reset readback plus bus mastering off before
initial queue writes. This is source hardening, not restart proof.

R1 requires explicit coordinator admission. Pin source, SDK provenance, ELF,
guest/IFS, and read-only corpus hashes. Use the existing licensed SDK and
one serialized lease (total cap 2 GiB, guest at most 1 GiB). Build with
`make qnx`. In the disposable guest, start only the split mount and record
both PIDs, frontend identity/ability checks, mapping equality, VERSION/ATTACH
and baseline conformance plus independent 1 MiB checksums. Send normal TERM
to the **frontend**; independently check mount disappearance, reset status,
queue disabled, bus master disabled and both PIDs gone. No kill campaign in
this candidate's R1. Stop at the first failed or missing gate; record a
sanitized receipt even on failure, and stop/reap the guest before releasing
the lease. No attempt budget is implied by this plan.


## Wave 1 QNX source checkpoint — not launchable for acceptance

`--mount-split-supervised` is a separate experimental mode; ordinary
`--mount-split` retains the R1 topology. The new outer process keeps the shared
physical allocation while starting exactly one backend child. The backend
still forks the R1 frontend; its parent-change fence therefore stays intact.
The supervisor records the device's BDF and stable PCI config identity before
fork; the child uses that BDF, acquires the exclusive handle and compares the
identity and physical extent before BAR or ring use. This matches the expected
device in a fixed topology, not a guarantee against physical hot swap.
The existing queue reset/status, queue-disabled and bus-master-off readbacks
still precede initial ring writes. There is no claim about old IRQ ownership.

The outer process is sole waiter for the worker and blocks ordinary stop
signals while holding the mapping. It parks after exact terminal reap or wait
failure; neither a clean exit nor a worker log releases DMA. Even normal TERM
of this experimental frontend leaves the supervisor parked, so this source
cannot satisfy the R2 cleanup gate. Do not SIGKILL the supervisor while the
guest is running; loss of the supervisor itself is outside this design.
No replacement, republish, release or replay path is wired. Host checks cover
the shared wait helper (including lost ownership and an unrelated child),
argument parsing and the existing models; they do not compile the QNX branch.

Open native review items: verify QNX fork/inheritance of the mapping and PCI
client state, then add supervisor-owned old IRQ/MSI-X teardown evidence and
independent PCI reacquisition, matching PCI/DMA identity, and ordered reset,
queue-disabled and bus-master-off readback before any ring reuse. Do not infer
IRQ cleanup from a device reset, a free IRQ number, or a terminal reap. A
future candidate also needs authenticated new endpoints and staged
VERSION/ATTACH while retaining the frontend; only the supervisor may authorize
recovery or release. No SDK, guest or serialized slot is needed for this
source checkpoint.

## R2 admission plan — blocked, do not launch this source

The [R1 target receipt](acceptance/hostshare-r1-20261208/target-pass.json) is
for `a8043d4`: it proved normal split operation and TERM cleanup, not death,
replacement, or replay. The changes above have not been built or booted on QNX.

1. Before asking for the serial lease, port and review the host ownership
   sequence as a surviving
   privileged supervisor that owns the exact worker child and holds the DMA
   allocation continuously, independently of either frontend or worker. Reap
   the expected child, restrict the replacement control channel to the
   intended peers, verify the same PCI device and DMA physical extent, and
   prove exclusive PCI reacquisition and old IRQ cleanup. Verify reset/queue
   readback and bus mastering off before clearing the ring. Publish only after
   VERSION/ATTACH; never let a worker announcement authorize DMA reuse or
   release. If ownership or any readback is unproved, keep the mapping pinned
   and fail closed. No retry loop; no simultaneous-owner-loss claim.
2. Gate the exact source/ELF, licensed SDK, stock guest/IFS, read-only corpus
   and host CI; record hashes and obtain coordinator approval after CANopy
   releases the exclusive slot (serialized, 2 GiB overall, SDK guest at most
   1 GiB). Baseline the R1 checks on that exact candidate before recovery.
   Keep in-flight replay disabled. First exercise a controlled between-RPC
   backend SIGKILL with the same open client FD. Use one reader in a
   quiescent mount: complete and verify a nonzero prefix, keep its FD open,
   block the reader on a separate control pipe, and exclude other mount
   traffic. Require a synchronized idle barrier with equal submitted/used
   indices and no pending frontend IPC, and hold that barrier through the
   exact-worker kill and reap. Release the reader only after replacement
   admission; do not use lseek, close or reopen on the client FD. Verify unchanged frontend
   PID, reap, same DMA mapping, ordered reset/IRQ/PCI and new worker PID/epoch,
   VERSION/ATTACH, rewalk/lopen identity, correct next offset and bytes.
   If a verified idle boundary is missing, stop instead of treating a timed
   kill as idle. Verify fail-closed behavior separately on a rejected proof.
3. Only if native quiescence and replacement safety are proven and the
   coordinator explicitly admits a candidate with in-flight replay enabled,
   run the full randomized 50–500 ms gate. Save the seed, monotonic times,
   frontend/worker identities and per-generation serial/operation/offset.
   Require at least 20 backend kills and 20 confirmed PID/epoch changes, at
   least five proven between descriptor publication and completion, no
   client read errors, matching independent 1 MiB checksums and conformance.
   Correlate submit/used timestamps with kill evidence; the pre-submit
   RPC_INFLIGHT marker or a missing completion log alone is not proof. If only
   between-RPC recovery is proven, label it as such, not an R2 full pass.
4. Measure frontend-death errno in a separate case without conflating it
   with backend death. For normal TERM require path disappearance, reset,
   queue and bus master disabled, IRQ detached, and all processes reaped.
   Stop at the first failed or missing gate, preserve sanitized receipts for
   passes and failures, and stop/reap the guest before releasing the lease.

## Between-RPC harness — host checkpoint and native wiring requirements

The next target case is **one worker death after a completed read and before
the next read on the same open file description**. A pass would cover only
this boundary. The source above is still not a launch candidate.

**Source review.** In `native/hostshare_supervisor.h`, the supervisor forks
before BAR/IRQ/channel setup and waits for one exact child. It does not
own the frontend, participate in frontend request admission, or retain the
worker's IRQ attachment identity. In `native/hostshare_split.h` the frontend
is still the worker's child; `split_backend_present` will reject the orphan's
old endpoint. That check must not be weakened for R1. For a future supervised
mode, give the frontend a lifetime independent of the worker and require a
supervisor-authenticated endpoint and generation change. Review QNX mapping
inheritance and PCI client initialization across fork explicitly. Neither
the present exact reap nor successful initial reset validates on-death IRQ
detach, cleanup, or replacement.

**Synchronized barrier.** Use a private control path separate from mount
requests. Bind all acknowledgments to one attempt ID, frontend and worker
identities, and current generation. A single-threaded probe opens once and
reads a known nonzero prefix, compares independent fixture bytes, then
signals READY on its control pipe. READY commits the probe to no more mount
calls until grant; it does not prove the frontend or worker is idle. Close
frontend admission at the dispatcher (including open/close/stat and
background traffic); wait for existing handlers, queued mount work and
outstanding `MsgSend` calls to drain. Then ask the worker to park at the
backend dispatch boundary after its final `MsgReply`, not from inside
`exchange`. Under the closed admission gate, snapshot the submitted/available,
device used and worker-consumed indices with the queue's memory ordering;
require all three equal and zero pending frontend IPC. Counter equality
alone is not proof. The worker must be unable to submit after acknowledging
the barrier. Do not wait on a sleep, scrape stdout as authority, or enqueue
the barrier behind a possibly blocked mount RPC. Hold mount admission closed
through kill, exact reap and replacement admission, with deadlines for
every phase. Reject concurrent traffic, stale/duplicate evidence and timeout.

**Proof and release.** The supervisor alone signals its recorded child while
the barrier is held and verifies terminal SIGKILL from its exact-child wait.
It independently verifies continuous DMA custody, exclusive PCI ownership and
matching device/physical extent, proves old IRQ/MSI-X teardown, and records
ordered device status, queue-disabled and bus-master-off readback before
ring reuse. Require an authenticated new worker/epoch and successful
VERSION/ATTACH before publishing the endpoint and granting the reader.
Evidence needs the underlying observations (old attachment/device identity,
readbacks and their timestamps), not merely a worker assertion or flags copied
from the model. No grant on missing proof; fence, leave DMA pinned, record the
failure and stop/reap the guest through the coordinated cleanup path.

**Same-open-FD check.** Use distinct expected slices prepared from the pinned
host corpus; do not calculate the expected bytes by reading the mount. Keep
one descriptor open, with no dup/seek/reopen or stdio read-ahead. Grant one
ordinary sequential read and require its exact length and bytes; also collect
the unchanged frontend/OCB identity, rewalk/lopen qid and next Tread offset in
the new generation. A matching suffix alone is not proof that the correct
remote file or offset was used. Set native IPC/read deadlines independently
of the control-pipe grant deadline. Check full conformance/checksums outside
the protected interval. Record sanitized evidence including phase order,
monotonic times, exact build and fixture provenance, offsets and result.
Preserve existing R1 and failed receipts unchanged.

`src/hostshare/idle_acceptance.py` models one-shot evidence ordering and the
READY/grant reader using real host FDs. Host tests replace the pathname while
the reader waits to distinguish an open descriptor from a reopen, check that
denial/EOF/timeout cannot cause a second read, and remove each proof field to
check fail-closed behavior. These tests inject observations; they cannot
authenticate QNX events, prove IRQ ownership, or authorize signaling/reset.
Native dispatcher and worker parking, independent ownership measurements,
replacement, and normal TERM cleanup remain unwired. No SDK/build/guest or
lease is requested for this checkpoint, and in-flight replay stays disabled.
