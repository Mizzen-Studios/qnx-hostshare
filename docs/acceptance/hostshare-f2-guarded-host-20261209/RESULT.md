# F2 guarded stock runner — host-only receipt

The staged SDK tree matched all 604 regular-file members of the exact
`cb140bc` Git archive. The retained build and queue exit files both say 0.
The compile log records `qcc -Vgcc_ntox86_64 -std=gnu11 -O0 -g0 -Wall -Wextra
-Werror -Wno-misleading-indentation` plus the Makefile input list and
`-lpci -lsocket`. The host SHA-256 matches the guest pin, and independent
string/symbol inspection found `--watch-config`, `config_watch`,
`mount_config_notify` and the imported notify/trigger/remove functions.
The prior `f8b3037` build and `cb140bc` have no changes under
`Makefile`, `native` or `core`. Identical ELF hashes are consistent with
identical build inputs; no cross-build or native execution was performed here.

The user journal records the SDK scope start at 12:14:58 UTC and an exec
watchdog timeout (`toolTimeoutMs=600000`) at 12:24:58 UTC; the scope ended
in the same second. The guard's durable record separately says
`reaped`, status **125**. The serial tail shows guest shutdown in progress,
not successful guest exit. The 600 seconds are the tool watchdog, not
the guard budget, build duration, or a clean shutdown status.

The genuine pinned ELF passed the exact production stager callbacks on
an echo-enabled Linux PTY (88.016s): 92,880 bytes, 497 ACKs, 498 echoed
commands, 896-byte maximum wire line, and exact independent `od` readback
and SHA-256. The shell was reaped and its staging destination removed.
See [sanitized measurements](receipt.json).

## Admission

`python3 tools/f2_guarded_launch.py STOCK_PIN EXACT_HOST_CI_RUN --stock-dir ABSOLUTE_STOCK_OUTPUT` is a
non-dispatching host preflight. Set the absolute ELF, manifest and receipt-base
paths as for R2, and bind the exact clean checkout with
`HS_STABLE_ADMITTED_SHA` and the F2 manifest with
`HS_STABLE_MANIFEST_SHA256`. It pins the retained F2 build and ELF, verifies
the exact successful host-only CI run and both stock image hashes, and
requires the shared guard to be idle. Only separately admitted target
operation uses `--submit`, a fresh `HS_SERVICE_RECEIPT`, and
`HS_F2_TARGET_ADMITTED_SHA` matching the exact commit. The R2 launcher
still refuses F2. Submission is not native acceptance.

The native oracle requires a distinct, promptly refused contender
(baseline read, nonzero sample status, original watcher alive, no new arm;
the retained client does not print errno), five paced edits with rearm,
the client's own 30-second select/quiet marker plus 30 seconds of host
fixture stability measured from the observed final arm, and fresh arms
after clean close and forced disconnect. Synthetic gates reject 28s after
arm even if 30s elapsed after write; they pass 30s after arm. Native
notifications, contender behavior, slot reuse, and TERM remain **NOT_RUN**.
