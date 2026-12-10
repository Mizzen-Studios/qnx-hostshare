> 20 November (historical): current-source custom tag/path native conformance PASS;
> default native compatibility BLOCKED by missing guest sha256sum before verified integrity/ELF execution, not complete current-source native
> acceptance. [Exact scope/evidence](acceptance/developer-handoff-20261119/coordinated-build4/RESULT.md).
> [Single default-run failure/cleanup](acceptance/default-final-20261120/RESULT.md).
> Historical native claims below retain their original source/ELF scope.

# Inspect HostShare without QNX

**Problem:** editing a host-side test input should not require rebuilding and
transferring a guest image. HostShare lets a QNX 8 application read that host
export through a read-only mount. QEMU exports the folder; the project provides
the bounded QNX integration. No writable/general-purpose filesystem claim.

## Watch, then inspect actual bytes
- [10 Dec F2 watcher video](https://youtu.be/MP3KsEEMqiU) and [recording receipt](acceptance/hostshare-video-capture-20261210/RESULT.md).
- [Separate 9 Dec R2 stock acceptance](acceptance/hostshare-f2-layout-stock-20261209/RESULT.md): between-request worker replacement, not owner death or mid-request replay.

- [November demo (historical)](https://youtu.be/O0SA7W6gFyE): externally hosted; playback and
  narration were not revalidated in this update.
- [Host edit/read transcript](acceptance/recording-20261115/host-edit.txt):
  host content changed and guest cat saw it without rebuild. Timing is an
  observation, not a latency guarantee.
- [One 1MiB checksum](acceptance/recording-20261115/checksum-1MiB.txt),
  [seven-file host corpus](acceptance/recording-20261115/corpus-before.json),
  [denied write](acceptance/recording-20261115/readonly.txt), and
  [recorded result and limits](acceptance/recording-20261115/RESULT.md).
- [Exact current contract and immutable source/ELF/image pins](CURRENT_CONTRACT.md).
  Default IRQ11, no qtest/PIRQ rewrite; MSI-X unproven (PCI_ERR_IRQ_CFG).
- [Actual pending-read ESRCH3](acceptance/recording-20261115/midread-result.txt)
  and [fresh remount](acceptance/recording-20261115/remount.txt). The read handler
  was paused **before RPC/DMA**: not active-DMA crash safety. Original EIO-only
  failure receipts remain failures; no errno translation or relabelled PASS.

These are recorded observations, **not execution in your browser**. You need no
QNX licence, SDK, binary, guest image or QEMU to read them or run host checks.

## Run host checks only

From the repository root with Python3, a POSIX shell, cksum and a C compiler:

~~~sh
PYTHONPATH=src python3 -m unittest discover -s tests -v
mkdir -p .local
cc -std=c11 -Wall -Wextra -Werror -pedantic -Icore core/transport.c core/protocol.c tests/test_core.c -o .local/test-core
.local/test-core
~~~

Host tests exercise models, the portable C core, fixture consistency, launch
preflight guards and documentation recipes. They do **not** run or prove the
QNX resource manager, PCI interrupts or native crash recovery.

## Review recorded stock results

Start with `make host-check` (no guest or SDK), then read the
[acceptance index](acceptance/README.md). November's developer-loop pass
and December's scoped F2/R2 pass are separate runs. The legacy native
quickstart is historical: the current launcher refuses that route before
QEMU. The receipt is not an independent native reproduction.

## Configurable read-only handoff — 19 November

See [operator recipe and current-source conformance status](DEVELOPER_HANDOFF.md).
Host checks are not native acceptance; historical pins and receipts stay unchanged.
