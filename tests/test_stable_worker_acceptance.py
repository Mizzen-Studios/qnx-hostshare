"""Portable reader and receipt gates; no native execution."""
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import stable_worker_acceptance as r2

START = f"HOSTSHARE R2 scope={r2.SCOPE} owner=10 worker=12 epoch=1 factory=11"
ROTATE = (f"HOSTSHARE R2 scope={r2.SCOPE} owner=10 old=12 worker=13 epoch=2 generation=1 "
          "serial=99 factory=11 reaped=12 signal=9 submitted=99 avail=99 used=99 consumed=99")
TERM = """TERM_RC=0
BACKEND_WAIT_RC=0
FRONT_ALIVE_RC=1
BACK_ALIVE_RC=1
PATH_ABSENT_RC=0
HOSTSHARE MOUNT TERM_DETACHED
HOSTSHARE R2 WORKERS_REAPED factory=11 worker=13
HOSTSHARE SPLIT_RESET status=0 queue_enable=0
HOSTSHARE SPLIT_PCI bus_master=0
HOSTSHARE SPLIT_IRQ detached
HOSTSHARE R2 DMA_UNMAPPED
HOSTSHARE R2 PCI_DETACHED
"""


class AcceptanceTests(unittest.TestCase):
    def test_replacement_receipt(self):
        self.assertEqual(r2.replacement(START + "\n" + ROTATE, 10, 11, 12), (13, 99, 99))
        for a, b in (("consumed=99", "consumed=98"), ("factory=11", "factory=10"),
                     ("signal=9", "signal=15"), ("reaped=12", "reaped=13"),
                     ("epoch=2", "epoch=3"), ("generation=1", "generation=2"),
                     ("worker=13", "worker=10"), ("serial=99", "serial=0")):
            with self.subTest(a=a), self.assertRaises(ValueError):
                r2.replacement(START + "\n" + ROTATE.replace(a, b), 10, 11, 12)
        for extra in (ROTATE, "HOSTSHARE R2 FENCED"):
            with self.assertRaises(ValueError):
                r2.replacement("\n".join((START, ROTATE, extra)), 10, 11, 12)

    def test_cleanup_receipt(self):
        self.assertTrue(r2.verify_cleanup(TERM, 11, 13))
        for line in TERM.splitlines():
            with self.subTest(line=line):
                damaged = TERM.replace(line + "\n", "")
                try:
                    self.assertFalse(r2.verify_cleanup(damaged, 11, 13))
                except ValueError:
                    pass

    def test_portable_client_keeps_open_file_after_rename(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            app, data, grant = (root / name for name in ("reader", "corpus", "grant"))
            subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra",
                            "-Werror", "-pedantic", "-DSAME_FD_STANDALONE",
                            ROOT / "native/mount_checksum.c", "-o", app], check=True)
            payload = bytes(range(256)) * 4096
            data.write_bytes(payload)
            prefix, total = r2.cksum(payload[:r2.BOUNDARY]), r2.cksum(payload)
            with subprocess.Popen([app, data, grant], stdout=subprocess.PIPE, text=True) as proc:
                try:
                    self.assertTrue(select.select([proc.stdout], [], [], 3)[0])
                    park = proc.stdout.readline()
                    identity = r2.parked(park, prefix)
                    self.assertEqual(identity[0], proc.pid)
                    self.assertFalse(select.select([proc.stdout], [], [], 0.1)[0])
                    data.rename(root / "old")
                    data.write_bytes(bytes(r2.TOTAL))
                    grant.touch()
                    out, _ = proc.communicate(timeout=3)
                    self.assertEqual(proc.returncode, 0)
                    r2.completed(park + out, identity, prefix, total)
                    with self.assertRaises(ValueError):
                        r2.completed(park + out.replace(f"start={r2.BOUNDARY}", "start=0"),
                                     identity, prefix, total)
                finally:
                    if proc.poll() is None:
                        proc.kill()
                        proc.wait()
            self.assertNotEqual(subprocess.run([app, data, grant], capture_output=True).returncode, 0)
