# HostShare F2 stock acceptance — preflight refused

**Native verdict: NOT_RUN.** The sole stock slot was not consumed.
The non-dispatching F2 launcher ran from clean source
`bb9e0e5cdf6180f6057c5ae1bde14140da0d63e8`; the exact host-only push
CI run [48310373920](https://github.com/Mizzen-Studios/qnx-hostshare/actions/runs/48310373920)
was successful. The retained build manifest passed validation. The
payload-ready receipt's evidence and source hashes matched; both its
staging result and the F2 host rehearsal tied 92,880 bytes to the
retained ELF SHA-256
`cc4368a973755a67013c128a4a71c456ed5cf589f0fd5e8d0efdeea88c289953`.

The launcher exited 1 at stock-file verification: `Wrong stock artifact: ifs.bin`.
The supplied candidate did not match the retained stock pin:

- Expected IFS SHA-256: `68bbe1b49a9b723c09d152773ee323ec6ab576eb29de933bfe3f08fdae21c753`.
- Observed IFS SHA-256: `c32816adefd3b9eac67a56f253a0e204ed5c93923bee7fda0de01b0d8e36b542`.

No alternative artifact was tried and no submission, rebuild, or boot
followed. A separate shared-guard idle check returned 0 and QEMU census
found zero processes. No runner terminal verdict, guest shutdown, cap
measurement, or guard reap exists for this non-dispatched attempt.
Neither CANopy nor EDU was launched.

## Input trace and correction

A later read-only hash check identified the refused IFS in the generic
`qnx-native` staging directory; its paired disk also does not match the
stock pin (SHA-256
`903598ddfcc0a3fc2f4a1907872676033f29e333cd02b5db4d5f460cd387f516`).
Both files in the retained November 13 stock output directory independently
match the original stock pin pair. The F2 launcher now requires an explicit
absolute `--stock-dir` with both files and ignores inherited image/disk
environment paths. It requires the historical pin pair and still verifies
the files before dispatch; the guarded runner verifies them again.
No image was modified.
