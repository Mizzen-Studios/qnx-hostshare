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

**Initial source review (before sibling frontend wiring below).** In `native/hostshare_supervisor.h`, the supervisor forks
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
The native source checkpoint below does not change what the host model proves.

### Native source barrier checkpoint — still blocked, do not launch

The experimental `--idle-barrier` modifier is accepted only with
`--mount-split-supervised`. A trusted launcher would provide a private
read-only pipe on stdin and write one `R` after the same-FD reader has finished
the prefix and committed to wait. No public mount RPC or stdout token can
close the gate. Children close the control FD; one fresh anonymous shared
mapping is the attempt scope (one worker, frontend, and generation 1).
The supervisor allows 60 seconds from fork for that request and 10 seconds for
the barrier. The mount loop atomically admits at most one synchronous handler.
If closure wins while a handler owns admission, that handler may finish; the
loop cannot admit another. The frontend acknowledges only after a receive
timeout that started with admission closed, a healthy frontend, and the last
IPC serial. Delivered traffic or pulses after closure are treated as competing
traffic and fence the attempt. This uses QNX's documented
[dispatch_block timeout rcvid](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/d/dispatch_block.html);
the source does not claim that a timeout proves no kernel queue activity
outside the receive observation. A fence never reopens admission.

The worker checks only between receives, after the prior reply (not inside
the virtqueue exchange). It checks the frontend serial, recorded worker and
generation, and hardware-ring available and used indices against its submitted
and consumed counters. It stops receiving even if that check fails. The
supervisor observes the park and independently samples its own mapping with
`mem_offset`, but then **always fences**. The sole exact-child waiter retains
the mapping even if the child exits. This is a source checkpoint, not a
native test harness: no native READY/grant reader, injected SIGKILL,
replacement or same-open-FD suffix has run or is authorized by the code.

Remaining gates and source review:

- **PCI/DMA and reset:** Parent-side `mem_offset` proves the sampled local
  extent only. Confirm QNX shared physical mapping lifetime/cache behavior
  and fresh PCI client state across fork. After exact reap the supervisor
  could try a fresh exclusive PCI attach for the pinned BDF, independently
  reread stable config identity and the same extent, and use fresh BAR
  mappings to perform bounded status-zero and queue-disabled readbacks
  followed by PCI command bus-master-off readback. Initial worker reset is
  not that evidence. Do not write ring memory or restore bus mastering
  before all fences pass.
- **IRQ/MSI-X:** The current worker creates and owns the interrupt attachment
  and capability setup. On its orderly path it can call `InterruptDetach`
  using its attachment ID and disable MSI-X, but those calls are not usable
  as on-death evidence. A replacement must have independent kernel-supported
  proof for the exact old attachment (or a redesign with supervisor-owned
  interrupt lifetime), plus capability/table and route cleanup where
  applicable. PCI-exclusive reacquisition and MSI-X config readback alone
  do not establish kernel detach; no such proof is wired.
- **Endpoint and reader:** Do not weaken the R1 parent check. Give the frontend
  independent lifetime, bind the supervisor's private control to the
  replacement's exact process identity, channel and monotonic generation,
  authenticate the sender/endpoint and complete VERSION/ATTACH before
  publication. Keep the admission gate closed until then. Verify the same
  OCB, qid and next Tread offset and compare independent suffix bytes. No
  mount admission restart or mid-RPC replay is implemented.
- **TERM:** An experimental frontend may detach the namespace on TERM, but
  the barrier-mode exit sends no old-endpoint shutdown RPC and is not a
  process, reset, IRQ or DMA cleanup receipt. A normal TERM test needs bounded
  admission drain, detach and independent path disappearance, coordinated
  worker reset, bus-master-off and IRQ/MSI-X teardown, exact child reaps and
  supervisor exit only after custody can safely be released. Stop/reap the
  whole guest for a fenced attempt; never kill just the custody holder.

Host CI exercises the shared C transitions including fork-shared publication,
draining an admitted handler, duplicate requests, peer/epoch/serial mismatches,
index mismatches and fence precedence. It does not compile the native branch.
No SDK build, guest launch or lease was used. The default mount and existing
receipts are unchanged.

### Post-reap evidence contract — host-tested, native providers absent

`core/post_reap.h` checks a supervisor-private attempt after an authorized
signal at the parked boundary and an exact terminal SIGKILL reap. It requires
two independent records for that attempt, old PID/generation and pinned
PCI/DMA identity:

- A supervisor-held exclusive PCI handle with continuous DMA custody and
  strictly ordered post-reap observations: acquire, confirm PCI memory decode,
  write full reset, read status zero, read back queue selector 0 and queue
  disabled with status still zero, then independently read PCI Command with
  bus mastering off and memory decode still on. A provider must retain
  exclusive custody across these observations and until safe handoff; an
  initial worker reset or a successful attach alone is not sufficient.
- A separate kernel/route observation that the exact recorded old interrupt
  attachment is detached and its exact route is retired. Capability state or
  a reusable IRQ number cannot stand in for either lifetime identity.
  The readbacks must be within the same monotonic attempt window.

The fresh-peer validator compares a supervisor-provisioned endpoint with the
authenticated transport observation: the same attempt, exact next generation,
different worker PID, fresh process and endpoint incarnations, and exact
channel. Reissued channel numbers alone convey no identity. These validators
do not collect or authenticate observations, implement a native transport, or
publish an endpoint. The portable tests use synthetic records to exercise
missing, stale, mismatched and out-of-order evidence.

The experimental native idle-barrier path reports a post-reap fence: it
provides neither an authorized supervisor signal nor complete PCI/reset, IRQ,
or fresh-peer evidence. It still parks and retains DMA. Remaining source work
includes native providers for both evidence records, uninterrupted ownership
through handoff, a frontend that survives the worker, authenticated
VERSION/ATTACH before publication, a bounded same-FD grant, and coordinated
TERM cleanup. There is no native restart, replay, or admission to run R2.


### Wave 1 sibling frontend checkpoint — recovery remains disabled

Only `--mount-split-supervised --idle-barrier` now forks the frontend and
worker as siblings. The supervisor owns both exact waits and the DMA mapping.
The frontend gets its **initial** PID/channel over a pipe whose only writer
after fork is the worker. The supervisor does not reap that worker before
the frontend returns from ConnectAttach or loses its sole lifeline writer.
Conversely, it retains the frontend PID until the worker is terminally
reaped, since the worker authorizes MsgReceive by local kernel sender PID.
The frontend uses the resulting coid without reconnecting, and negotiates
generation 1 VERSION/ATTACH before mounting. This is startup provenance, not
an authenticated replacement or evidence that numeric identifiers are fresh
across generations. The ordinary R1 parent fence and startup path remain.

Worker loss closes admission permanently; the mounted frontend and its OCBs
are not exited or recreated by the supervisor. A subsequent read cannot
continue across this fence. TERM of the frontend leaves the dispatcher and
attempts namespace detach; the frontend's exit closes a private pipe. A
still-owning worker stops service on loss of that writer (even if parked) and
enters its existing reset/command/IRQ cleanup. No worker acknowledgment or
exit authorizes release. The supervisor may reap both children but deliberately
parks with the mapping. This is not a complete or bounded TERM receipt.

After exact worker reap the supervisor independently samples its mapping
and reads pinned BDF identity and PCI command state without writing device or
ring memory. `POST_REAP_SAMPLE` is diagnostic only: no exclusive handle,
status/queue reset readback, or exact old IRQ/route teardown is established.
The public QNX 8 [InterruptDetach reference](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/interruptdetach.html)
describes detaching a live attachment by ID; it does not supply an
independent old attachment **and route** receipt suitable for this gate.
Use a supported independent provider or move IRQ ownership to the supervisor;
do not promote a worker exit or a PCI command sample into proof. There is no
supervisor-directed kill, replacement attach, reader grant, or replay.

**Build and admission gates.** Do not launch this checkpoint for acceptance.
Before target admission, review/complete the exclusive PCI and reset provider,
exact IRQ/route provider, authenticated replacement negotiation with admission
still closed, same-open-FD grant, and bounded TERM with independent path and
quiescence evidence. For the first separately approved SDK build, pin the
source commit and green host CI, licensed SDK version/provenance, and build
with `make qnx` (`qcc -Vgcc_ntox86_64`, warnings as errors); record ELF hash.
Review the actual QNX APIs and fork/PCI-client, shared physical mapping,
pipe, coid and reap behavior rather than treating the portable tests as
native evidence. Before any boot, pin/hash the guest/IFS and independent
read-only corpus and obtain the coordinator's serialized lease (2 GiB total,
guest at most 1 GiB). Rebaseline default/R1 behavior on the exact build and
validate fail-closed and normal TERM separately. Only after the native
prerequisites and baseline pass, admit one synchronized between-RPC case
with unchanged frontend and client FD, verified new PID/generation,
rewalk/qid/next offset, independent suffix and full checksum. Preserve
sanitized failures; no randomized or in-flight campaign is part of Wave 1.


### Wave 1 API review — old route still unproved

Reviewed the locally retained QNX 8 interface headers (`pci/pci.h`,
`pci/cap_msix.h`, `sys/neutrino.h`, `sys/mman.h`) and the public QNX
reference. No SDK or guest was started.

- **PCI ownership:** `pci_device_attach(bdf, pci_attachFlags_e_EXCLUSIVE, …)`
  can establish current PCI-server exclusivity on success. Associate the
  handle with the pinned BDF (`pci_bdf`), re-read stable config identity,
  and sample the retained physical extent. The handle must remain live
  throughout reset and through a reviewed handoff; attach success cannot
  identify which old IRQ route was retired. `DETACH_DISCONNECT` describes
  matched client detach and disconnect, not a worker-death receipt. PCI
  discovery/config APIs can connect before attach; the current supervisor
  discovers the device before fork. The reviewed declarations do not
  establish that the child's inherited library state is fresh. Confirm a
  supported per-process initialization path before implementing this provider.
- **Device state:** With the exclusive handle and freshly validated memory
  BAR/common-config bounds and decode, full reset and actual MMIO readbacks
  can establish device status and queue-0 state. Require an independent
  config read after clearing PCI Command bus-master enable; a write echo
  is not a readback. Fail on missing access, mismatches or deadline, and
  never touch the DMA ring as part of this check. The host validator now
  rejects omitted/misordered reset, disabled memory decode bracketing the
  MMIO, wrong queue selector, and status that is no longer zero at the
  queue readback. It still consumes synthetic records only. No native
  attach, MMIO write or command write was added.
- **Kernel attachment vs platform route:**
  [InterruptQuery](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/interruptquery.html)
  documents a handler lookup by ID with PID/TID/vector and reports ESRCH
  for an ID that does not match an attached IST. That could contribute
  kernel-side evidence only with a trusted pre-death match to this worker's
  actual attachment and validated target support; the current worker does
  not publish such an observation to the supervisor. The source query
  reports current handler count and a controller-specific destination, not
  retirement of a specific PCI route allocation. `pci_device_read_irq`
  reports assigned vectors; MSI-X enable/mask/table state reports current
  configuration. The ICI MSI-X get/remap declarations likewise supply no
  documented allocation-lifetime retirement receipt. In INTx mode, an empty
  shared vector would not prove retirement of this PCI function's route
  either. Do not equate ESRCH, zero handlers, a disabled capability, a
  reusable IRQ, or worker reap with exact old route retirement.

The immediate blocker is a supported provider that binds the exact old
attachment and route allocation to the pinned PCI device before death and
proves both retired afterward, or a reviewed redesign with supervised IRQ
and route ownership and explicit teardown evidence. Until then the native
post-reap sample stays read-only and always fences with the DMA mapping
retained. PCI-client/DMA lifetime, native acquisition and bounded reset
readback, authenticated replacement VERSION/ATTACH, same-FD grant and
bounded TERM cleanup remain open. Default mount and R1 were not changed;
recovery and fault injection remain disabled.

### Stable transport owner — a narrower recovery target

The public QNX 8
[`pci_device_detach()`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.pci_server/topic/pci_device_detach.html)
reference says the attaching software calls detach to return resources after
disabling enabled capabilities. The
[capability reference](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.pci_server/topic/pci_device_cfg_cap_disable.html)
describes MSI/MSI-X capability operations, and
[`pci_device_read_irq()`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.pci_server/topic/pci_device_read_irq.html)
describes enumeration of assigned IRQs. None of those references, or the
interrupt references above, documents an independently queryable receipt
that binds a dead client's **specific** route allocation to its retirement.
This is a finding about the interfaces reviewed, not a claim that no supported
BSP or vendor-specific evidence could exist.

A different design avoids needing to retire a route **when an RPC worker
dies**. Separate three lifetimes:

| Component | Exclusive responsibility |
|---|---|
| Resource manager | Mount, OCBs, logical offsets and admission; no PCI or DMA authority. |
| Stable transport owner | Exclusive PCI handle, BAR mappings, IRQ attachment and MSI-X route, physical DMA allocation, queue publication/completion, wire-session authority and orderly teardown. |
| Disposable RPC worker | Logical work over a private, generation-bound IPC endpoint; only validated requests and copied results, no device handle, interrupt ID authority, physical address or mapping. |

Start the owner with fresh process-local PCI state. Do not fork/exec the worker
with privileged credentials, PCI-related descriptors, hardware mappings or
authority to program the ring. Only the owner translates a validated logical
operation into descriptors, and it must reject old-generation work.
For a between-RPC replacement, close frontend admission, drain the last
operation, and have the owner prove no outstanding submission or undelivered
completion. Park, kill and exactly reap the RPC worker. Keep the original
device/route and pin continuously owned; do not detach/reacquire or reset
hardware merely because a logical worker died. Before reopening admission,
bind a fresh authenticated worker/endpoint/generation and validate the wire
session policy: either retain proven owner-held 9P state or explicitly
re-establish VERSION/ATTACH and rewalk/check qid. Require the native
same-OCB, same-open-FD and next-offset proof, independent suffix bytes,
and bounded TERM cleanup. TERM still needs a reviewed sequence: drain,
reset/read back status and queue, independently read bus mastering off,
detach the owner's attachment through the authorized thread, disable MSI-X
and detach PCI using supported target APIs, then release DMA only with
adequate teardown evidence; fence on uncertainty.

`make host-check` runs `tests/test_stable_owner.py`: a real POSIX owner
process creates anonymous backing and launches worker subprocesses by exec
with a fresh private socket only. The fixture parks, refuses reads, SIGKILLs
and exactly reaps the parked worker, still refuses reads, binds a new
generation, then returns the next offset's exact suffix on the same client
socket. A separate negative case kills the owner after worker reap and
observes terminal EOF on that connection. This models custody and admission;
it has no DMA pin, QNX identity binding, mount/OCB, hardware idle observation,
9P negotiation, DMA teardown or active-I/O kill. The owner-death case does not
establish device safety or any behavior with DMA active.

**Decision gate:** The redesign is a plausible basis for a separately scoped
*between-RPC logical-worker replacement* milestone, not a solution to the
original F1/R2 requirement to survive loss of the queue/hardware-owning backend
(including verified active requests). If the original target stays fixed, the
next gate is supported target-specific evidence for exact old IRQ/route
retirement plus DMA containment, or an independently survivable lower-level
transport that takes custody and can prove quiescence. Without that, keep
hardware-owner loss terminal; do not respawn, reuse DMA, remount transparently
or inject native faults. If the narrower milestone is approved, first review a
source-only native ownership split and its isolation, idle, identity, same-FD
and teardown evidence plan. No native source, run flags, default/R1 behavior
or receipts changed here. Native restart, fault injection and replay remain
disabled; no SDK build, guest or lease was used.

### Current approved R2 scope

**between-request RPC worker replacement, with the PCI/IRQ/DMA owner kept alive**

This supersedes earlier R2 proposals above. Do not exercise transport-owner
death, mid-request replay, or IRQ/MSI-X release after owner death. R1 and its
receipts are unchanged. `--mount-stable-worker` is an unbuilt native candidate:
the owner starts an unprivileged factory before allocating DMA or acquiring
PCI/IRQ state. Private sockets carry copied validation requests. A blocked
SIGUSR1 is consumed by the owner only at the dispatch boundary; it checks ring
indices and peer state before asking the factory to kill/reap/replace its
worker. The frontend connection, 9P session, and queue remain unchanged.
A failed worker gate fences the peer. Worker epochs are separate from the
unchanged 9P session generation.

The host C test runs 20 replacements and checks validated IPC before and after
each change. The native admission still needs a same-open-descriptor checksum
and offset transcript, proof of both PID custody and idle indices on every
replacement, conformance, and normal TERM cleanup. One remaining QEMU run only,
after coordinator handoff and review. Combine F2 only if ready by Dec 10,
18:00 UK; otherwise use that slot for R2 alone.
