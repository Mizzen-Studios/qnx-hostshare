"""Host-only receipt gates and portable client compilation."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from config_reload_acceptance import CONFIGS, run, verify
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


    def exercise_paced_edits(self, *, fault=None):
        # Synthetic serial observations and clock: real disposable in-place
        # writes, not QNX notify or measured native wall-time.
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            config = root / "config.txt"
            config.write_bytes(CONFIGS[0])
            inode = config.stat().st_ino
            now = 0
            marks = []
            calls = []
            report = {}

            def call(label, _cmd, _timeout=None):
                nonlocal now
                calls.append(label)
                if label == "f2-unarmed":
                    return ""
                if label == "f2-client":
                    self.assertEqual(config.read_bytes(), CONFIGS[0])
                    return ""
                if label.startswith("f2-observe-"):
                    _, _, checkpoint, attempt = label.split("-")
                    i = int(checkpoint) - 1
                    now += 1
                    self.assertEqual(config.read_bytes(), CONFIGS[i])
                    self.assertEqual(config.stat().st_ino, inode)
                    if attempt == "1":
                        data = CONFIGS[i]
                        prefix = f"RELOAD edit={i}" if i else "BASELINE"
                        marks.append(f"HOSTSHARE F2 {prefix} crc={cksum(data)} bytes={len(data)}")
                    arms = i + (attempt != "1" and fault != "missing-arm")
                    return "\n".join(marks + ["HOSTSHARE F2 CONFIG_ARMED"] * arms)
                arm = "HOSTSHARE F2 CONFIG_ARMED"
                if label == "f2-contender":
                    self.assertEqual(config.read_bytes(), CONFIGS[0])
                    return "\n".join([marks[0], arm, "F2_PRIMARY_RC=0",
                                      f"F2_CONTENDER_RC={0 if fault == 'contender-admitted' else 1}"])
                if label == "f2-wait":
                    now += 28 if fault == "short-quiet" else 30
                    return "\n".join(marks + ["HOSTSHARE F2 QUIET seconds=30", "F2_WAIT_RC=0"] + [arm]*6)
                if label.endswith("-launch"):
                    return ""
                if label.endswith("-armed"):
                    n = 7 if label == "f2-reuse_after_close-armed" or fault == "no-disconnect-reuse" else 8
                    data = CONFIGS[-1]
                    return "\n".join([f"HOSTSHARE F2 BASELINE crc={cksum(data)} bytes={len(data)}"] + [arm]*n)
                if label.endswith("-disconnect"):
                    self.assertIn('kill -KILL "$F2_PID"', _cmd)
                    return "F2_KILL_RC=0\nF2_WAIT_RC=137"
                if label == "f2-abort":
                    return ""
                self.fail(f"unexpected command: {label}")

            def exercise():
                run(call, "/guest/app", "/guest", "/mounted", "/guest/owner",
                    root, report, clock=lambda: now)

            if fault == "missing-arm":
                with self.assertRaisesRegex(ValueError, "next arm"):
                    exercise()
                self.assertEqual(calls[-1], "f2-abort")
                self.assertEqual(report["edits"], [])
                self.assertEqual(config.read_bytes(), CONFIGS[0])
            elif fault == "short-quiet":
                with self.assertRaisesRegex(ValueError, "quiet evidence too short"):
                    exercise()
                self.assertNotIn("client_closed", report)
            elif fault == "contender-admitted":
                with self.assertRaisesRegex(ValueError, "contender"):
                    exercise()
                self.assertEqual(report["edits"], [])
            elif fault == "no-disconnect-reuse":
                with self.assertRaisesRegex(ValueError, "arm count"):
                    exercise()
                self.assertTrue(report["reuse_after_close"])
                self.assertNotIn("reuse_after_disconnect", report)
            else:
                exercise()
                self.assertEqual(report["arms"], 8)
                self.assertTrue(report["second_watcher_refused"])
                self.assertTrue(report["reuse_after_close"])
                self.assertTrue(report["reuse_after_disconnect"])
                self.assertTrue(report["client_closed"])
                self.assertEqual(report["seconds_since_final_arm"], 30)
                self.assertEqual(len(report["edits"]), 5)
                for i, edit in enumerate(report["edits"], 1):
                    self.assertEqual((edit["crc"], edit["bytes"]),
                                     (cksum(CONFIGS[i]), len(CONFIGS[i])))
                    self.assertLessEqual(edit["armed_before"], edit["written"])
                    self.assertLess(edit["written"], edit["reload_and_next_arm_seen"])
                self.assertEqual(calls[-1], "f2-reuse_after_disconnect-disconnect")

    def test_paced_edits_wait_for_every_rearm(self):
        self.exercise_paced_edits()

    def test_missing_arm_aborts_without_edit(self):
        self.exercise_paced_edits(fault="missing-arm")

    def test_quiet_marker_without_elapsed_time_is_rejected(self):
        self.exercise_paced_edits(fault="short-quiet")

    def test_contender_must_be_independently_refused(self):
        self.exercise_paced_edits(fault="contender-admitted")

    def test_slot_must_be_reused_after_disconnect(self):
        self.exercise_paced_edits(fault="no-disconnect-reuse")
