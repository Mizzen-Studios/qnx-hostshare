# Host-only diagnosis — 2026-12-09

The retained native serial transcript (SHA-256
`3c1fe6327e1eccedfc691a3e286de1bd131c9e0f6ea87fd4a7f2e1a74a9258ba`)
contains the following first checkpoint sequence (excerpt):

```text
R2_F2_CLIENT_END
HOSTSHARE F2 BASELINE crc=2294688021 bytes=28
R2_F2_OBSERVE_1_1_END
```

The baseline was printed at lines 3589, 5758, 7926, 10094, 12262 and
14430. Each checkpoint read both the client log and the mount owner's
log. The last checkpoint ended at line 16596 with
`R2_F2_OBSERVE_1_6_END`. Across the full capture there is no
`HOSTSHARE F2 CONFIG_ARMED`, reload record, or client select-error message.
The deadline expired before any edits.

**No arm marker was emitted in the captured logs; this was not a missed
or misparsed arm line.** The mount logs that marker only when
`iofunc_notify` reports an armed registration and the watch was previously
unarmed. The transcript cannot distinguish failure to reach that branch
from a registration the existing logging did not observe. Actual kernel
registration is unverified; the native verdict stays FAIL. There is no
evidence-based parser fix. A future separately authorized investigation
would instrument callback entry, action, return status, and the armed
out-parameter to distinguish these cases. No build or boot was made.

## Source trace (host-only follow-up)

1. The captured launch command includes `--mount-stable-worker
   --watch-config`. The mount sets the watch flag and installs
   `mount_config_notify` as its notify callback.
2. The client opens the watch FD, computes the baseline using a separate FD,
   prints it, then calls `select` for read readiness on the watch FD. The
   baseline comes **before** the first arm by design; it does not prove the
   mount initialized the watch.
3. The mount attaches watch state only for a regular file whose relative
   connect path is exactly `config.txt`. A successful open and baseline
   can coexist with an unwatched FD. Even on the right path, initialization
   requires the 9P getattr reply to mark both size and mtime valid and
   supply a valid mtime nanosecond field. Otherwise notify returns EIO before
   calling the helper. The retained logs do not record those fields.
4. The callback can also return ENOSYS for an unwatched FD, EBUSY for a
   competing watch, or EIO if the clock read fails. It logs CONFIG_ARMED
   only when the QNX helper reports a newly armed notification. Under
   [QNX's notify contract](https://qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_notify.html),
   poll-and-arm can return readiness rather than arm; the code passes
   no ready conditions for a fresh, nonpending watch.

There is no unconditional dead end in the source. Exact path matching and
metadata validity are concrete ways for baseline to succeed without arming,
but the capture cannot prove either occurred or that the callback was
entered. The native result remains FAIL; no instrumentation, rebuild or
boot was run.

## Wire-layout correction (2026-12-09, host only)

The retained native serial command opened `/mnt/host/config.txt` under
the same mountpoint the owner used; the expected relative watch key is
`config.txt`. The retained host corpus contains that regular file with
size 28 and mtime 1796836053. No raw Rgetattr reply was retained.
[QEMU's local 9P server implementation](https://github.com/qemu/qemu/blob/v8.2.2/hw/9pfs/9p.c#L1258-L1284)
copies both fields from stat and marks them valid in the BASIC mask
(0x7ff); HostShare requested that mask. This is source plus corpus
evidence, not a capture of the failed boot's reply.

The decoder was one 64-bit field early: after blocks, atime starts at
body offset 73 and mtime at 89. The watch gate read offset 89 as mtime
nanoseconds. With the corpus timestamp this compares 1796836053 against
1000000000, rejects the metadata, and leaves the watch uninitialized.
The notify callback would then return EIO rather than arm. The host fix
corrects the timestamp offsets in watch and stat, with a wire-layout
fixture that uses a modern epoch timestamp. The native result is still
FAIL; no native rebuild or retest was performed.
