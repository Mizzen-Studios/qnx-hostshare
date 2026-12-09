# F2 layout-fix SDK attempt — harness timeout (2026-12-09 UTC)

One guarded SDK-builder session from `71500ff5ea45823c99bb0e663dfb9c70cc422aed`.
The controller reached its 540-second job deadline before observing the
terminal queue result. Post-run collection found compiler and queue exit
0 and a completed queue record, but does not override the harness timeout.
The resulting ELF hashes to
`969ade16cf89e632f1da6afc1c0794df2c4bcac241bf4576c65de807ea455a4e`,
distinct from the old `cc4368a9` ELF.

QMP recorded guest-originated shutdown; QEMU exited 0 and was reaped.
Guard idle and zero remaining QEMU verified; neither queue showed pending
work. Host limit 2 GiB, peak 1,252,143,104 bytes, no cap or OOM events.
No retry, PTY rehearsal, stock preflight or stock boot. F2 watcher,
same-FD 1 MiB recovery and conformance were not rerun.
