# Layout-fix stock acceptance

One guarded stock boot. The retained SDK queue job matched the dispatched
script, both exit codes were zero, and all 615 archived file contents
matched build commit 71500ff5. Host objdump did not decode the ELF; readelf
identified x86-64. The 92,960-byte ELF matched the recorded hash and passed
full echo-enabled PTY staging (497 ACKs, 498 echoes, maximum 896 bytes).
The pinned IFS and disk matched before and after execution.

- F2 PASS: five paced changes, 31.575 seconds after final arm, contender
  refused, watcher slot reused after close and disconnect.
- R2 PASS: between-request worker replacement with PCI/IRQ/DMA owner
  alive, same descriptor resumed and completed checksum-matched 1 MiB,
  conformance passed. No claim of owner-death or mid-request recovery.
- Cooperative service teardown, QEMU exit 0, detached cgroup removed,
  production guard idle and no remaining emulator. Full guest OS shutdown
  was not independently established.

A private copy of the SDK worker now allows 900 seconds to observe job
completion instead of 540; a future run must also increase its outer guard
budget to cover that window and teardown. Neither builder nor stock was rerun.
