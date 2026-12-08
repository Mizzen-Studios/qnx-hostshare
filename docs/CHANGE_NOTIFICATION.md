# F2 opt-in config change notification — host core only

The portable change detector polls at 100 ms only when armed, compares
qid.path/vers, mtime and size, and emits one pending change per arm. Failed or
invalid metadata cannot synthesize a change. Initial metadata is a baseline,
not an event. The last delivered baseline survives rearm. Multiple updates
within one interval may coalesce; equal metadata is not evidence of equal bytes.

Native work remaining: opt-in per-path resource-manager `iofunc_notify` state,
a select-compatible condition and release on close, and dispatch scheduling
that samples Tgetattr while watchers are armed without concurrent queue users.
For replacement-by-rename, a retained fid is not a path watch: rewalk and
compare identity at the path or explicitly scope the demo to in-place edits.
The sample must reopen/read config, report the hash after each event, and
demonstrate five paced edits with five independently matched hashes and 30
seconds of silence. Host unit tests prove only metadata-state transitions,
not those native behaviors.

This may share the single remaining QEMU run with
between-request RPC worker replacement, with the PCI/IRQ/DMA owner kept alive
only if ready by Dec 10 at 18:00 UK. Otherwise use the slot for R2 alone,
subject to coordinator handoff and review. No recovery claim.
