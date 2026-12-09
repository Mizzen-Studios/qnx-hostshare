# HostShare F2 stock target — 2026-12-09

**F2 native verdict: FAIL.** One authorized stock boot under the production guard;
no retry. The watcher printed the expected baseline (CRC 2294688021, 28 bytes),
but the initial arm was not observed within the checkpoint budget
(`ValueError: reload or next arm did not arrive`). No paced edits were made;
notification delivery and subsequent watcher checks were not reached.

- Before push, a host-only payload in the same detached service runner proved
  the exact CI lookup against run 48345790482 and was reaped with exit 0.
  Fix `020e2c1d47655db1965b2ba3e1262ced7819b2f0` passed
  [exact host-only push CI](https://github.com/Mizzen-Studios/qnx-hostshare/actions/runs/48357569972).
  The dry payload, new preflight and target worker all recorded GitHub CLI
  SHA-256 `662572c0e8c661f82e79b594aa46b584e58bea4ad54218cfd7d64843b65a2a9d`.
  CI admission criteria were unchanged.
- Verified IFS `68bbe1b49a9b723c09d152773ee323ec6ab576eb29de933bfe3f08fdae21c753`,
  disk `0aee00c281f8eeb5b02c66555ed9517e317bb1503002a19dbf2b0155de336532`
  and ELF `cc4368a973755a67013c128a4a71c456ed5cf589f0fd5e8d0efdeea88c289953`.
  Preflight returned `PREFLIGHT_READY` before the sole submission. All five
  pinned inputs (including manifest and stock pin) passed post-run hashing.
- Guest ELF readback matched all 92,880 bytes before execution. The runner
  recorded worker replacement, a same-FD 1 MiB read, matching checksum, and
  read-only conformance with the host corpus unchanged. These checks do not
  imply F2 notification acceptance.
- Guest-owned service TERM teardown passed. QEMU exited 0 and was reaped by
  the runner; this is not a claim of full guest OS shutdown. Memory peaked at
  697,446,400 bytes with no max/OOM events; the detached unit was capped at
  one CPU, 2 GiB RAM, zero swap, nice 15, and 1,810 seconds.
- Detached service exited 1; independent collection verified the previously
  populated cgroup had been removed. The production guard recorded
  `reaped`, status 1; the guard returned idle and the QEMU census was zero.

Private serial, command logs and raw receipts were retained locally, not published.
