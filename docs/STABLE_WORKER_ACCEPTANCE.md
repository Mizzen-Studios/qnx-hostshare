# R2 acceptance preparation — host only, native NOT_RUN

Scope: **between-request RPC worker replacement, with the PCI/IRQ/DMA owner kept alive**.
This excludes transport-owner death, mid-request replay, and IRQ/MSI-X release
after owner death. This is not the historical broad R2 pass. R1 and its
receipts and default invocation stay unchanged.

`tools/stable_worker_acceptance.py::run` is an acceptance harness for the
existing serial command/save callbacks, not a launcher. A coordinator must
review and bind it into the separately admitted exact-source/pinned native
workflow before spending the single remaining boot. Use a fresh private guest
scratch directory, the usual 1 MiB + conformance corpus, and no other mount
clients or external signals in the interval. If startup identity cannot be
proved, do not signal a guessed PID; preserve logs and leave teardown to the
approved outer runner.

1. Start the opt-in line-IRQ stable-worker mount. Verify both split frontend
   and owner identities and obtain the factory and initial worker IDs.
2. Open the 1 MiB fixture once; verify the prefix POSIX CRC and real
   SEEK_CUR offset 524293. Wait for a fresh private grant outside the mount.
3. Send USR1 to the owner job only. Require the same owner/factory, the
   factory's exact SIGKILL reap of its old child, a distinct replacement PID,
   epoch 2 with unchanged session generation 1, and equal submitted/available/
   used/consumed ring indexes at the owner dispatch boundary. Only then grant
   the reader. No external worker signal and no active request deliberately
   in flight. One controlled replacement, not a fault campaign.
4. Check the same reader PID/FD, resumed and final offsets, EOF, and independent
   full-file CRC. Run conformance and check the host corpus stayed unchanged.
5. TERM the validated frontend while the owner is alive. Require namespace
   detach, clean wait and dead frontend/owner, exact factory/current-worker
   reap, confirmed queue reset and bus-master clear, and normal IRQ, DMA and
   PCI detach. Recheck the final log for unchanged replacement evidence.

Host tests cover portable process custody, reader behavior on local files and
strict record predicates. They do not establish QNX signal/FD semantics,
dispatch timing or real transport behavior. The native build and all target
gates remain NOT_RUN. Combine F2 only if ready by Dec 10 18:00 UK; otherwise
use the admitted boot for R2 alone.
