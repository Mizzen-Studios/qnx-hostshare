# HostShare F2 offline build and host staging passed; target NOT_RUN

One coordinator-admitted launch of the existing Linux SDK builder compiled
only `qnx_hostshare` from reviewed source
`cb140bc5ea7167acf04f1e4e1e025822e921a60a`. All 604 archived file contents
matched the staged source after the run. No install, login, retry or target boot.

- `make qnx` used `qcc -Vgcc_ntox86_64` (GCC 12.2.0), GNU C11 and
  `-Wall -Wextra -Werror`. Build and queue both returned 0.
- ELF: 92,880-byte QNX x86-64 PIE, interpreter `/usr/lib/ldqnx-64.so.2`.
  Independent host SHA-256 matched the guest pin:
  `cc4368a973755a67013c128a4a71c456ed5cf589f0fd5e8d0efdeea88c289953`.
- SDK qcc SHA-256: `97beb779f03034da4f829111569cfb5e1953942896690a5f9174798967d9fc33`.
- SDK environment SHA-256: `cf2a534405000e2a4552e027a75f5a43e1562667fd12210c88763bc354325555`.
- Compiler log SHA-256: `742f8f5ebf70ad6be83b7d61da622845f501a1521f97bbe663815d6b7ff191d0`.

The production guard owned the VM, launched directly by its worker inside
a synchronous scope. Pre-launch checks required a 2 GiB host memory cap,
zero swap, one CPU quota, 64 tasks, nice 15, and a 64 MiB reserve. Guest:
1 GiB, one vCPU, TCG 256 MiB, no NIC, fresh isolated job queue. Full-run
resource telemetry was not recovered.

**Shutdown caveat:** Guest ACPI shutdown visibly began, but the tool timed
out at 600 seconds before clean shutdown was confirmed. The durable guard
verdict was **reaped, status 125**, not normal exit. Independent host checks
found the guard idle, lease free, scope inactive with no cgroup, no QEMU
remaining, and no pending primary or isolated SDK queue entries.

The exact F2 ELF passed production serial staging in an echo-enabled Linux
PTY: 92,880 exact bytes via `od`, matching independent SHA-256, 497 ACKs,
498 echoed commands, 896-byte maximum line, and 87.953 seconds. The rehearsal
shell was reaped and its destination removed. The ELF was never executed.
Native notify, rearm, five-edit pacing and the 30-second quiet window remain
unverified. This receipt is not target admission.
