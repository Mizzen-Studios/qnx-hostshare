# Related QNX projects

HostShare is not the first QNX virtio-9p guest driver. Its demonstrated scope
is a read-only x86_64 PCI/INTx host-edit loop with passive boot mount, ordinary
QNX I/O and normal detach on the pinned QNX/QEMU topology. The entries below
describe what the linked projects document, not benchmark or acceptance results.

- [Eclipse S-CORE qnx_unit_tests virtio9p](https://github.com/eclipse-score/qnx_unit_tests/tree/main/src/common/virtio9p)
  includes a resource manager, 9P session code and an MMIO transport for QNX VM
  test infrastructure. [Pinned implementation history](https://github.com/eclipse-score/qnx_unit_tests/commit/3a08b28c6597ff93d6a82cafdcac9a74778eb069)
  shows this path in April 2026.
- [gvergine/qnx-fs-9p](https://github.com/gvergine/qnx-fs-9p) targets a QEMU
  ARM64 guest, using MMIO rather than HostShare's tested x86_64 PCI path.
- [kodebooth/qnx-virtio](https://github.com/kodebooth/qnx-virtio) is a broader
  QNX 8 VirtIO driver project.
- [SeongRaeNoh/fs-9p](https://github.com/SeongRaeNoh/fs-9p) describes host-folder
  mounts for testing QNX 8 code from make, CTest and git bisect; it overlaps
  directly with the edit-and-test workflow.
