import importlib
import json
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
check = importlib.import_module("check-stock-receipt").check
RECEIPT = ROOT / "docs/acceptance/hostshare-f2-layout-stock-20261209/receipt.json"


class StockReceipt(unittest.TestCase):
    def test_recorded_fixture(self):
        check(json.loads(RECEIPT.read_text()))

    def test_refusals(self):
        for section, field, value in [
            ("f2", "seconds_since_final_arm", 28),
            ("f2", "reuse_after_disconnect", False),
            ("f2", "arms", 7),
            ("same_fd", "boundary", 0),
        ]:
            with self.subTest(field=field):
                r = json.loads(RECEIPT.read_text())
                r[section][field] = value
                with self.assertRaises(ValueError):
                    check(r)

    def test_bad_crc_and_order(self):
        for key, value in [("crc", 0), ("armed_before", 0)]:
            r = json.loads(RECEIPT.read_text())
            r["f2"]["edits"][1][key] = value
            with self.assertRaises(ValueError):
                check(r)

    def test_recording_projection(self):
        check_recording = importlib.import_module("check-stock-receipt").check_recording
        path = ROOT / "docs/acceptance/hostshare-video-capture-20261210/receipt-sanitized.json"
        stock = json.loads(RECEIPT.read_text())
        check_recording(json.loads(path.read_text()), stock)
        for key, bad in [("baseline", {}), ("edits", []), ("ifs_sha256", "bad"),
                         ("quiet_seconds_after_final_arm", 28), ("stopped_reaped", False)]:
            with self.subTest(key=key):
                r = json.loads(path.read_text())
                r[key] = bad
                with self.assertRaises(ValueError):
                    check_recording(r, stock)

    def test_recording_rejects_numeric_lookalikes(self):
        checker = importlib.import_module("check-stock-receipt")
        path = ROOT / "docs/acceptance/hostshare-video-capture-20261210/receipt-sanitized.json"
        stock = json.loads(RECEIPT.read_text())
        for field, value in (("target_boots", True), ("qemu_exit_rc", False),
                             ("baseline", {"bytes": 28.0, "crc": 2294688021})):
            r = json.loads(path.read_text())
            r[field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                checker.check_recording(r, stock)
        r = json.loads(path.read_text())
        r["edits"][0]["edit"] = True
        with self.assertRaises(ValueError):
            checker.check_recording(r, stock)

    def test_recording_malformed_containers(self):
        checker = importlib.import_module("check-stock-receipt")
        path = ROOT / "docs/acceptance/hostshare-video-capture-20261210/receipt-sanitized.json"
        stock = json.loads(RECEIPT.read_text())
        for field, value in (("baseline", None), ("edits", {}), ("edits", [None]),
                             ("quiet_seconds_after_final_arm", 10**310)):
            r = json.loads(path.read_text())
            r[field] = value
            with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                checker.check_recording(r, stock)

    def test_full_receipt_rejects_numeric_lookalikes(self):
        for path, field, value in [(("f2",), "arms", 8.0),
                                   (("f2", "edits", 0), "edit", True),
                                   (("same_fd",), "fd", 3.0),
                                   (("checksum_1MiB",), "bytes", 1048576.0)]:
            r = json.loads(RECEIPT.read_text())
            row = r
            for key in path:
                row = row[key]
            row[field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                check(r)

    def test_loader_rejects_duplicate_nested_fields(self):
        load = importlib.import_module("check-stock-receipt").load_receipt
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "receipt.json"
            path.write_text('{"f2":{"arms":7,"arms":8}}')
            with self.assertRaisesRegex(ValueError, "duplicate receipt field: arms"):
                load(path)
