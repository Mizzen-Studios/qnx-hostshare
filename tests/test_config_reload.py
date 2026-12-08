"""Host-only receipt gates and portable client compilation."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from config_reload_acceptance import verify
from stable_worker_acceptance import cksum


class ConfigReloadTests(unittest.TestCase):
    def test_receipt_rejects_duplicate_bad_hash_missing_quiet_and_failure(self):
        fixtures = [f"mode={i}\n".encode() for i in range(6)]
        records = [f"HOSTSHARE F2 BASELINE crc={cksum(fixtures[0])} bytes=7"]
        records += [f"HOSTSHARE F2 RELOAD edit={i} crc={cksum(data)} bytes=7"
                    for i, data in enumerate(fixtures[1:], 1)]
        records += ["HOSTSHARE F2 QUIET seconds=30"]
        text = "\n".join(records)
        self.assertTrue(verify(text, fixtures, 0))
        for bad in ("\n".join(records[:-1]), text.replace("bytes=7", "bytes=8"),
                    "\n".join(records + [records[5]])):
            with self.assertRaises(ValueError):
                verify(bad, fixtures, 0)
        with self.assertRaises(ValueError):
            verify(text, fixtures, 1)

    def test_ordinary_always_ready_host_file_is_not_notification_evidence(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            app, config = root / "reload", root / "config.txt"
            config.write_bytes(b"mode=0\n")
            subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra",
                            "-Werror", "-pedantic", "-DCONFIG_RELOAD_STANDALONE",
                            ROOT / "native/mount_checksum.c", "-o", app], check=True)
            result = subprocess.run([app, config], capture_output=True, timeout=3)
            self.assertNotEqual(result.returncode, 0)
            self.assertNotIn(b" F2 QUIET ", result.stdout)
