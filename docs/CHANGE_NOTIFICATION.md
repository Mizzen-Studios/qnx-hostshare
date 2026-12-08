# F2 opt-in config change notification — host-checked, native NOT_RUN

The portable change detector compares qid.path/vers, mtime and size, sampling
at most every 100 ms while armed. Failed or invalid metadata cannot synthesize
a change. Initial metadata is a baseline, not an event. Multiple edits within
one interval may coalesce; equal metadata is not evidence of equal bytes.

The QNX source candidate adds `--watch-config` to ordinary `--mount` or
`--mount-stable-worker`, for **one watching open of regular root-level
config.txt**. The watch uses that open's fid and is explicitly limited to
in-place edits, not replacement-by-rename, remove/recreate or directories.
Default mounts and R1 do not install the notification handlers. Dispatch
samples Tgetattr on the existing single thread; there is no separate queue
user. A change triggers INPUT once; readiness stays set until acknowledged
by a nonempty read request on the watching descriptor (EOF is also a valid
reply). Closing removes the registration. This is a demo notification
condition, not the usual always-readable semantics of a regular file.

`qnx_hostshare --reload-config /mnt/host/config.txt` waits with select, reopens
and reads the config after every event, reports POSIX CRC and byte count,
acknowledges on the original FD, then requires 30 seconds of silence after
five edits. Use a synthetic config no larger than 64 KiB. Wait for the first
`HOSTSHARE F2 CONFIG_ARMED` in the server log before editing. For each of five
distinct in-place writes, independently record host cksum and timestamp,
wait for the matching reload and the **next** server arm before editing again,
and allow the full final quiet interval. Compare the captured sample log
with `tools/config_reload_acceptance.py`; preserve the separate edit/arm
timing log. An ordinary Linux regular file cannot validate select semantics.

Remaining: native build and review of QNX dispatch timeout, select/notify,
notification cleanup and metadata visibility; five matching paced edits and
one measured quiet interval on target. Do not treat this source or host tests
as native readiness. If admitted together, perform R2 with no F2 watcher
armed, then run F2 and close its watcher before normal TERM. The single
remaining target boot may combine these only if F2 is ready by Dec 10 18:00
UK; otherwise R2 alone. R2 is limited to **between-request RPC worker
replacement, with the PCI/IRQ/DMA owner kept alive** and excludes
transport-owner death, mid-request replay and IRQ/MSI-X release after owner
death.
