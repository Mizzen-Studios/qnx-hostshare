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

## Host-only evidence

`make host-check` passed (135 Python tests plus compiled C checks).
The focused tests cover metadata polling, read acknowledgement and rearm in
the portable detector, edit pacing, rejection of a quiet marker without
elapsed time, and rejection of an ordinary always-readable host file as
notification evidence.

The production staging callbacks were rehearsed end-to-end in an
echo-enabled Linux PTY with the production destination length. Both runs
hit the 896-byte probe limit without exceeding it. The send/ACK sequence and
every data offset were audited; `od` readback matched the input byte for
byte, and an independent file hash matched. Neither payload was executed.

| Payload | Bytes | Data chunks | ACKs | Echoed commands | Host seconds |
| --- | ---: | ---: | ---: | ---: | ---: |
| Retained cross-built **R2** ELF (pinned in the receipt below; not F2) | 92,880 | 495 | 497 | 498 | 91.203 |
| Synthetic ELF-magic fixture (256 KiB; not cross-built) | 262,144 | 1,402 | 1,404 | 1,405 | 252.817 |

ACK totals include the line probe and init; echo totals also include the
readback command. These timings do not predict QNX serial performance or
establish native F2 readiness.

## Admission and remaining native gates

The [guarded stock R2 run](acceptance/hostshare-r2-guarded-20261209/receipt.json)
completed separately and did not request F2. That boot is spent. The R2 runner
still rejects `--with-f2`. Do not reopen that route or use its receipt as
notification evidence. R2 is limited to **between-request RPC worker
replacement, with the PCI/IRQ/DMA owner kept alive** and excludes
transport-owner death, mid-request replay, and IRQ/MSI-X release after owner
death.

F2 needs a separately authorized native run. First cross-build and pin the
exact F2 candidate; rehearse its actual payload through the host staging path,
then verify exact bytes before execution on target. Host builds do not compile
the QNX resource-manager path. Validate the QNX dispatch receive timeout,
`select`/notify delivery, read acknowledgment and rearm on the original FD,
single-watcher restriction, close/disconnect cleanup, and visibility of
in-place host metadata edits. Require five independently checksummed edits
paced by six arm observations, a measured quiet interval of at least 30
seconds, clean client close and normal teardown. No SDK or target was used for
this host follow-up.
