# QNX HostShare — edit on the host, read in QNX

**10 Dec recording:** [video](https://youtu.be/MP3KsEEMqiU) · [recording-run receipt](docs/acceptance/hostshare-video-capture-20261210/RESULT.md).

A bounded read-only virtio-9p host-folder driver for QNX 8. Edit development inputs without rebuilding the guest image. Apache-2.0; not a production or writable filesystem. [November demo (historical)](https://youtu.be/O0SA7W6gFyE).

Recorded QNX serial output ([original transcript](docs/acceptance/recording-20261115/host-edit.txt)):

```text
# cat /mnt/host/hello.txt
HostShare host edit observed without rebuild.
```

```text
Host editor → read-only export → QEMU virtio-9p → QNX resource manager → cat / stat / read
```

## Native reproduction requirements (not needed for host checks)

- **QNX SDK:** QNX SDP 8.0 (free non-commercial licence).
- **Target:** QEMU x86_64 guest; no physical target hardware required.
- **Toolchain:** SDP 8.0 C/C++ toolchain (`qcc` / `q++`); the documented native C build uses `qcc`. Python 3 for host tooling; a host C compiler for portable checks.
- **Build and run:** Follow the [full build and run instructions](docs/RUN_NATIVE.md).

## Five-minute HOST ONLY judge path

No QNX hardware, SDK, image or QEMU required. From the repository root with Python 3 and a C compiler:

1. Read [the judge evidence path](docs/JUDGES.md): actual host-edit/read, checksums and denied writes.
2. Run the reference checks locally:

~~~sh
PYTHONPATH=src python3 -m unittest discover -s tests -v
mkdir -p .local
cc -std=c11 -Wall -Wextra -Werror -pedantic -Icore core/transport.c core/protocol.c tests/test_core.c -o .local/test-core
.local/test-core
~~~

These exercise HOST models, not QNX PCI interrupts, mounted I/O or native crash recovery.

Preview the folder handoff without any SDK files or guest:

~~~sh
python3 tools/preview-handoff.py --tag dev-inputs --mountpoint /mnt/dev-inputs
~~~

This prints an **unvalidated template**, not a launch command or native PASS. A tag is simply the shared folder label that QEMU and QNX must match. Real operation still requires [strict external-file validation](tools/README.md) and separate native authority.

## Evidence at a glance

| Evidence route | State |
|---|---|
| Recorded journey | Bounded source-bound observations; not current live health. |
| HOST checks | Run `make host-check`; Python and portable C checks are not native acceptance. |
| Native / reproduction scope | Attempt 3 PASS for boot mount, developer loop, conformance and normal detach. [Exact status](STATUS.md). |
| Repository | PUBLIC; earlier private-state wording is stale. |

**Demo in QEMU; not a safety or latency claim.** Historical default-route receipts retain their original source/ELF pins, not current-source default acceptance. [Licensed reproduction](docs/RUN_NATIVE.md) is separate and not authorized by this HOST path. No SDK, secret, image or binary is distributed.

## Native boot and developer loop

Attempt 3 passed: the read-only share mounted at boot before the first serial
command, the PID guard worked, default conformance passed, the SDK-built client
was read back byte-for-byte and ran successfully, and normal TERM detached the
share. This is scoped to the tested QNX/QEMU setup, not production or hardware
acceptance. [Attempt 3 evidence](docs/acceptance/boot-loop-20261126/final3/RESULT.md)
and the [status page](STATUS.md) preserve the earlier outcomes.

## Why QNX
[Related QNX and VirtIO projects](docs/PRIOR_ART.md).

The QNX resource manager exposes read-only host files via virtio-9p, PCI and interrupt/pulse completion. Per-open read state and explicit denied mutations turn an exported development folder into bounded ordinary QNX I/O.

## How we used AI

Developed with an AI coding agent under human direction: implementation, tests, documentation and evidence review were AI-assisted. HOST checks and recorded native receipts support only their stated scope; AI output is not independent human learner validation, attestation or QNX acceptance.

**December stock acceptance:** [F2 and R2 stock receipt](docs/acceptance/hostshare-f2-layout-stock-20261209/RESULT.md) · [acceptance index](docs/acceptance/README.md).

- **F2:** five paced changes, 31.575 seconds after final arm, contender refused, watcher slot reused after close and disconnect.
- **R2:** between-request worker replacement with PCI/IRQ/DMA owner alive, same descriptor resumed and completed checksum-matched 1 MiB, conformance passed. This excludes transport-owner death, mid-request replay, and IRQ/MSI-X release after owner death.

Host objdump did not decode the ELF; readelf identified x86-64. Full guest OS shutdown was not independently established.
