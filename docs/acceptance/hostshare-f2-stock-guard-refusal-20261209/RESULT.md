# HostShare F2 stock — guarded pre-boot refusal

**Native verdict: NOT_RUN.** The one authorized dispatch failed closed
before QEMU was called. Zero boots; no retry or other lane launched.

- Runner `96e8ebfcf498ef42d3d49383135463335d22a6c3` passed exact
  [host-only push CI](https://github.com/Mizzen-Studios/qnx-hostshare/actions/runs/48345790482).
  The explicit stock directory supplied the original IFS
  `68bbe1b49a9b723c09d152773ee323ec6ab576eb29de933bfe3f08fdae21c753`
  and disk `0aee00c281f8eeb5b02c66555ed9517e317bb1503002a19dbf2b0155de336532`.
  Both, the original pin, the retained manifest and the ELF were unchanged
  by post-dispatch hash checks.
- Non-dispatching launcher returned `PREFLIGHT_READY`. The detached unit
  started at 16:12:05 UTC, with 1 CPU quota, 2 GiB memory maximum,
  zero swap, nice 15 and a 1,810s outer runtime cap (1,800s guard budget).
- The guarded runner revalidated retained build provenance and attempted
  the in-service exact GitHub CI check. It failed with
  `FileNotFoundError: [Errno 2] No such file or directory: 'gh'`.
  The invoking shell can resolve GitHub CLI, but the user service
  manager's PATH does not include its installation directory.
  This check precedes creation of the native started receipt and QEMU
  spawn. There is no guest shutdown, native resource measurement, serial
  staging or F2 notification verdict to report.
- Unit exited at 16:12:06 UTC with exit status 1. The durable guard
  verdict is `reaped`, status 1. Independent collection verified that
  the previously populated service cgroup was removed; the guard
  returned idle and the final QEMU census found zero processes.

Private guard log and service metadata are retained outside the Git
index. Before any separately authorized dispatch, prove the exact CI
lookup from the detached service environment with a host-only rehearsal;
keep the in-service check fail-closed.
