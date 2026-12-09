# HostShare F2 stock preflight refused — no target boot

**Payload-ready: FAIL. Native: NOT_RUN. Stock boot used: 0 of 1.**
No native launcher was invoked and no retry was made. No SDK rerun.

The retained 92,880-byte F2 ELF independently hashed to
`cc4368a973755a67013c128a4a71c456ed5cf589f0fd5e8d0efdeea88c289953`.
Its [SDK and exact-ELF Linux PTY receipt](../hostshare-f2-sdk-20261209/RESULT.md)
is unchanged. Preflight used clean commit
`8750f9a0bf2f5b7e439230f30b54c1315cd6e3d5`, whose
[exact host-only CI](https://github.com/Mizzen-Studios/qnx-hostshare/actions/runs/48301540227)
passed. Neither proves native acceptance.

At 12:27:59 UTC the production guard's `check-idle` acquired and released
the canonical lease with the journal idle. No QEMU process or pending
`.sh` / unreconciled `.running` entry in the primary or isolated SDK queue
was found. The prior SDK attempt had a durable **reaped, status 125**
verdict after teardown timeout; normal guest shutdown is not established.
There was no F2 target process to shut down or reap.

## Pre-payload harness gate

The stock R2 launcher explicitly denies F2. There is no separate reviewed,
CI-pinned guarded F2 stock launcher in the audited checkout. The shared
F2 pacing helper is not sufficient for admission: its host clock measures
from the final **write**, not the start of the final armed quiet window.
A synthetic boundary check using the existing pacing-test fixture accepted
2 seconds before the final arm observation plus only 28 seconds afterward,
despite the test requiring rejection of a short quiet period. The existing
helper also lacks independent checks of second-watcher rejection and
watcher slot reuse after close/disconnect. No R2 results were used as F2 evidence.

Native delivery, dispatch timeout, original-FD acknowledgment/rearm, five
real edits, the full quiet window, contention, cleanup and normal teardown
remain unverified. Raw host checks and the synthetic boundary-test output
remain private.
