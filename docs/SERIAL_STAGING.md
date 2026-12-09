# Shared serial staging and detached runner

The rehearsals below are host-only. The [extra R2 stock boot](acceptance/hostshare-r2-20261209/RESULT.md)
failed at host-side staging; the prior interrupted R2 receipt is unchanged. The
pinned stock evidence does not establish a guest-readable alternate media
route; HostShare's own working mount cannot bootstrap HostShare.

## EDU / CANopy contract

- Adopt tools/serial_readback.py and its pinned recording_transport.match_lines
  dependency. Exchange sends one LF-terminated command (maximum **896 wire
  bytes** including LF). Disable and check TTY echo first. A non-mutating
  full-length shell/TTY probe checks the long argument's actual length and
  returns a standalone ACK before destination initialization. Failure
  aborts; no smaller-chunk fallback or retry.
- Stage at most 256 KiB per file with up to **192 data bytes** per octal
  command, sized before writing to fit the actual destination and counter
  widths. Require one exact standalone nonce/sequence/offset ACK for each
  invocation, under a 900s global budget. HostShare uses 20s per exchange
  and paces at most 96 wire bytes per burst with 10ms spacing. Never retry
  writes. ACKs are not file-integrity evidence.
- Check guest od -An -v -tx1 status and parse uniquely framed actual file
  bytes under a readback limit of 120s inside the global deadline. Compare
  the complete bytes; compute SHA-256 over the observed bytes. No chmod or
  execute until it passes. Persist metadata and failure offsets, never
  raw encoded payload/echo/od output. Deliberately validate any custom
  destination grammar.
- Rehearse with each lane's own retained ELF(s). The whole controller,
  including the owner of its canonical lease and all emulator descendants,
  must run inside one detached service. No borrowed parent lease or nested
  QEMU unit. This is not permission to boot.

## Launch and reconcile

Set HS_SERVICE_RECEIPT to a fresh absolute private directory under an
ignored .local directory. HostShare's shell wrapper submits a user service:
1800s runtime, 10s stop grace, 1 CPU, 2 GiB RAM, no swap, nice 15.
Other lanes can use:

    python3 tools/bounded_runner.py launch "$RECEIPT" --seconds 1020 -- COMMAND ARG...

The user manager must outlive the originating shell and run cgroup v2
(linger was enabled on the rehearsal host). No reboot survival is promised.
Submission is not completion. From a new controller:

    python3 tools/bounded_runner.py collect "$RECEIPT" --wait 30

Exit 0 means service exit 0 plus verified subtree emptiness; 1 means
terminal failure plus verified emptiness; 2 means not yet verified. The
captured cgroup must have populated 0 or have been removed. Service
timeout/cleanup is not a clean guest reap; also require the lane's own
terminal receipt and gates. If submission is uncertain, inspect the named
unit and original receipt; do not launch again. Keep all private receipts.

## Rehearse without QNX

    python3 tools/rehearse-staging.py "$PRIVATE_ELF" "$PINNED_SHA256" "$FRESH_RECEIPT"

This uses the real HostShare exchange/readback callbacks over Linux shell
pipes and never executes the staged ELF. It does not validate QNX commands,
TTY behavior or throughput.

On 2026-12-09, the retained 92,880-byte R2 ELF passed full byte comparison
and SHA-256 verification in 86.028 seconds, with 486 exact ACKs including
probe and initialization. The detached unit exited 0 and its captured
cgroup was removed. In a separate host run, SIGKILL of the submitting
controller left a TERM-ignoring service runner and descendant alive under
systemd; the 6s runtime and 10s stop grace produced a durable timeout/KILL
result and positive removal of the captured subtree. Neither test loaded
the ELF or used QEMU, an SDK job, or the native lease.


## R2 fixture lease custody (host only)

The R2 launcher confirms the user manager holds a duplicate of the **locked
open file description** before spawning a guest. Descendants do not need to
inherit a descriptor. The preserved FD store remains independent of the
launcher, including when the launcher is killed. Collection checks terminal
state and the captured populated cgroup before clearing the store; if
emptiness cannot be verified, do not manually clear it. The user manager
must stay alive; this is not a manager-death or reboot guarantee.

With systemd 254+ and cgroup v2, run the host-only proof with a fresh fixture:

    python3 tools/rehearse-custody.py "$FRESH_PRIVATE_RECEIPT"

The rehearsal uses its own flock file inside that receipt. It kills the
service main process, checks lock contention while the stopped simulated
guest and its descendant are being torn down, then checks cgroup emptiness
and successfully reacquires the file after collection. It touches neither
the native lease nor QNX.

On 2026-12-09 this test retained the fixture flock across 502 checks while
the killed launcher's service subtree was still populated. The durable
terminal status was signal/KILL, the captured cgroup was removed, and the
fixture became acquirable after collection. A separate host pipe rehearsal
of the retained 92,880-byte ELF passed exact bytes and SHA-256 with 486 ACKs
in 86.925s. Neither result is native acceptance.
