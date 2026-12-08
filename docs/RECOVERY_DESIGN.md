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

`core/backend_ipc.[ch]` implements the depth-one message envelope and regular-file
read controller. The receiver checks message size, generation, serial, 9P
tag/type and read-only request shape. No DMA address crosses the envelope.
The controller commits bytes and offset only after validating the reply. It
allows one retry after confirmed worker death and a successful platform
restart callback; ambiguous loss, unproved reset and stale replies fence
the controller. Reopen must return the original qid.path; this is an object
identity check, not a snapshot of mutable file contents.

`make host-check` exercises the controller over Unix seqpacket IPC with
forked workers. It kills and reaps 20 workers after receipt and before reply,
reconstructs 1 MiB byte-for-byte, and verifies the no-proof, ambiguous loss,
stale generation/serial/tag, and changed-object cases. The host callbacks
supply synthetic reset and reopen results. These tests do not use QNX,
MsgSend, PCI, interrupts, or DMA.

Native integration is not enabled. Before R1 runtime, wire a private
credential-restricted MsgSend channel, resource-manager OCB generation,
VERSION/ATTACH and rewalk/lopen, and frontend-retained DMA ownership. Pin
the executable/source and define the reset readback, bus mastering, IRQ
teardown and process reaping checks. An unavailable proof must keep the
queue fenced: do not clear, reuse, or release DMA on the strength of an
IPC error or a worker announcement. If safe ownership cannot be established,
do not run the mid-RPC kill gate.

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

The candidate wires VERSION/ATTACH and regular-file reopen, but deliberately
does **not** classify MsgSend failure as confirmed worker death or register a
restart callback. Generation remains 1. No native source was built or run at
this checkpoint. Respawn requires a surviving privileged supervisor that
keeps DMA pinned, reaps the old backend, verifies exclusive PCI reacquisition
and reset before reuse, and publishes a new connection/generation only after
VERSION/ATTACH. Do not promote this candidate as a recovery demo.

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
