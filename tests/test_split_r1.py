"""Host transcript checks; neither builder nor target is invoked."""
import os
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import split_r1

START = """HOSTSHARE SPLIT_FRONTEND pid=42 backend=41 generation=1
HOSTSHARE SPLIT_DMA matching_contiguous_extent=16384
HOSTSHARE SPLIT_FRONTEND ABILITIES IO,MEM_PHYS,PATHSPACE,INTERRUPT denied
HOSTSHARE MOUNT READY /mnt/host READONLY
HOSTSHARE PRIVILEGE uid=65534 euid=65534 gid=65534 IO_REACQUIRE_RC=-1 errno=1 ROOT_REACQUIRE_RC=-1 errno=1
"""
STOP = """TERM_RC=0
BACKEND_WAIT_RC=0
PATH_ABSENT_RC=0
FRONT_ALIVE_RC=1
BACK_ALIVE_RC=1
HOSTSHARE MOUNT TERM_DETACHED
HOSTSHARE SPLIT_RESET status=0 queue_enable=0
HOSTSHARE SPLIT_PCI bus_master=0
HOSTSHARE SPLIT_IRQ detached
"""

class SplitR1Tests(unittest.TestCase):
    def test_start_checks_identity_dma_and_privilege(self):
        self.assertEqual(split_r1.frontend_pid(START, 41, '/mnt/host'), 42)
        for damaged in (START.replace('pid=42', 'pid=0'), START.replace('backend=41', 'backend=22'),
                        START.replace('generation=1', 'generation=2'), START.replace('extent=', 'unknown='),
                        START.replace('uid=65534', 'uid=0'), START + START):
            with self.assertRaises(ValueError):
                split_r1.frontend_pid(damaged, 41, '/mnt/host')

    def test_stop_checks_both_pids_and_teardown(self):
        self.assertTrue(split_r1.verify_stop(STOP))
        for old, new in (('TERM_RC=0', 'TERM_RC=1'), ('BACK_ALIVE_RC=1', 'BACK_ALIVE_RC=0'),
                         ('queue_enable=0', 'queue_enable=1'), ('bus_master=0', 'bus_master=1'),
                         ('PATH_ABSENT_RC=0', 'PATH_ABSENT_RC=1')):
            self.assertFalse(split_r1.verify_stop(STOP.replace(old, new)))
        with self.assertRaises(ValueError):
            split_r1.verify_stop(STOP + 'TERM_RC=0\n')
        self.assertIn('kill -TERM 42;', split_r1.stop_command(42, 41, '/mnt/host', '/data/log'))
        with self.assertRaises(ValueError):
            split_r1.stop_command(41, 41, '/mnt/host', '/data/log')

    def test_admission_check_precedes_io(self):
        env = {**os.environ, 'HS_R1_ADMITTED_SHA': ''}
        cmd = [sys.executable, str(ROOT/'tools/run-native-suite.py'), '--split-r1', '--conformance',
               '--stock-pin', '/deliberately/nonexistent', '--image-kind', 'stock', '--run-id', 'hostshare-r1']
        proc = subprocess.run(cmd, env=env, text=True, capture_output=True)
        self.assertEqual(proc.returncode, 2)
        self.assertIn('coordinator-admitted source SHA', proc.stderr)
        proc = subprocess.run([*cmd, '--midread'], env=env, text=True, capture_output=True)
        self.assertEqual(proc.returncode, 2)
        self.assertIn('no other lane', proc.stderr)
