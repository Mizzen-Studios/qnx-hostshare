"""F2 stock selection tests; no guest launch."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from f2_guarded_launch import stock_files


class F2StockInputTests(unittest.TestCase):
    def test_stock_pair_comes_from_explicit_directory_and_stays_pinned(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            stock = base / 'stock'
            stock.mkdir()
            image, disk = (stock / name for name in ('ifs.bin', 'disk-qemu'))
            image.write_bytes(b'stock image')
            disk.write_bytes(b'stock disk')
            wrong = base / 'ifs.bin'
            wrong.write_bytes(b'other image')
            pin = base / 'pin.json'
            expected = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in (image, disk)}
            pin.write_text(json.dumps(expected))
            with patch('f2_guarded_launch.HISTORICAL_STOCK', expected):
                with patch.dict('os.environ', HS_IFS=str(wrong), HS_DISK=str(wrong)):
                    self.assertEqual(stock_files(stock, pin), (image, disk))
                disk.write_bytes(b'other disk')
                with self.assertRaisesRegex(ValueError, 'Wrong stock artifact: disk-qemu'):
                    stock_files(stock, pin)
                pin.write_text(json.dumps(dict(expected, **{'disk-qemu':
                    hashlib.sha256(disk.read_bytes()).hexdigest()})))
                with self.assertRaisesRegex(ValueError, 'historical stock pin pair'):
                    stock_files(stock, pin)
