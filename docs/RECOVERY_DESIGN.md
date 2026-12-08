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
