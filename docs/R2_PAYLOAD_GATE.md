# R2 stock payload gate (host only)

**Scope:** between-request RPC worker replacement, with the PCI/IRQ/DMA owner kept alive.

**Excluded:** transport-owner death, mid-request replay, and IRQ/MSI-X release after owner death. F2 is not ready in this runner: it explicitly denies `--with-f2` on the stable-worker route. No F2 claim or bundled attempt. R1 remains unchanged.

Run `python3 tools/rehearse-staging.py RETAINED_ELF EXPECTED_SHA256 NEW_RECEIPT_DIR`.
The host PTY uses the production callbacks, complete retained 92,880-byte
ELF and production UUID-length destination (mapped to a private path of
identical length only after command construction). Require VERIFIED, digest
equal to the pinned retained manifest, 188-byte chunks, 497 ACKs including
the probe and init, 498 independently seen complete echoes including
readback, and a maximum of 896 bytes. Require exact actual file-byte
readback, independently checked file hash, reaped shell and absent staging
directory. A Linux PTY pass is not a QNX pass.

Before a separately admitted stock attempt, pin runner/stager bytes and
clean exact-commit CI against this receipt; validate manifest, SDK
provenance, full build-input inventory and both immutable stock pins.
Require verified shared-guard custody/reap, known phase deadlines and
teardown reserve; no fallback on ambiguity. A target pass still requires
same-boot exact readback before execution, same-FD continuation and checksum,
ordered owned worker replacement without changing transport owner,
conformance and cooperative TERM proof, and durable reaped/lease-release
receipts. Do not amend or merge prior incurred boot receipts.
