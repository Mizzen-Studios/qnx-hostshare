# Acceptance evidence

**10 Dec recording:** [video](https://youtu.be/MP3KsEEMqiU) · [recording-run receipt](hostshare-video-capture-20261210/RESULT.md).

- [Stock F2 and R2 regression PASS](hostshare-f2-layout-stock-20261209/RESULT.md) ([structured receipt](hostshare-f2-layout-stock-20261209/receipt.json)).
- [Earlier F2 native failure](hostshare-f2-stock-target-20261209/RESULT.md) and [diagnosis](hostshare-f2-stock-target-20261209/DIAGNOSIS.md).
- [Earlier guarded R2 pass](hostshare-r2-guarded-20261209/receipt.json).

Host objdump did not decode the ELF; readelf identified x86-64. Full guest OS shutdown was not independently established. R2 excludes transport-owner death, mid-request replay, and IRQ/MSI-X release after owner death.

Check the December receipt against the public fixtures without a guest:

```sh
python3 tools/check-stock-receipt.py docs/acceptance/hostshare-f2-layout-stock-20261209/receipt.json
```

This checks internal consistency, not receipt authentication or native execution.
