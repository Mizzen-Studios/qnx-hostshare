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
