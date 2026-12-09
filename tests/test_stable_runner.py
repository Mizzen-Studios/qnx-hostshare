"""Host rehearsal with scripted serial replies, not QNX evidence."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from test_stable_worker_acceptance import r2, START, ROTATE, TERM
from config_reload_acceptance import CONFIGS, run as f2_run

ROOT = Path(__file__).resolve().parents[1]
READY = START + """
HOSTSHARE SPLIT_FRONTEND pid=20 backend=10 generation=1
HOSTSHARE SPLIT_DMA matching_contiguous_extent=16384
HOSTSHARE SPLIT_FRONTEND ABILITIES IO,MEM_PHYS,PATHSPACE,INTERRUPT denied
HOSTSHARE PRIVILEGE uid=65534 euid=65534 gid=65534 IO_REACQUIRE_RC=-1 errno=1 ROOT_REACQUIRE_RC=-1 errno=1
HOSTSHARE MOUNT READY /mnt/host READONLY
"""


class RunnerRehearsal(unittest.TestCase):
    def exercise(self, *, bad=None, combined=False):
        with tempfile.TemporaryDirectory() as tmp:
            corpus = Path(tmp)
            data = bytes(range(256)) * 4096
            (corpus / "1MiB").write_bytes(data)
            if combined:
                (corpus / "config.txt").write_bytes(CONFIGS[0])
            pre, full = r2.cksum(data[:r2.BOUNDARY]), r2.cksum(data)
            park = f"HOSTSHARE SAME_FD PARK pid=30 fd=3 offset={r2.BOUNDARY} crc={pre}\n"
            done = f"HOSTSHARE SAME_FD DONE pid=30 fd=3 start={r2.BOUNDARY} offset={r2.TOTAL} crc={full}"
            checks = f"HOSTSHARE CHECKSUM {full} {r2.TOTAL} /mnt/host/1MiB\nCHECK_RC=0"
            replies = {
                "R2_R2_SCRATCH_END": "R2_SCRATCH_RC=0",
                "R2_R2_START_END": "R2_OWNER=10",
                "R2_R2_READY_1_END": READY,
                "R2_R2_READER_END": "R2_READER=30",
                "R2_R2_PARK_1_END": park,
                "R2_R2_ROTATE_END": "R2_SIGNAL_RC=0",
                "R2_R2_PROOF_1_END": ROTATE + "\n" + START,
                "R2_R2_RELEASE_END": "R2_GRANT_RC=0",
                "R2_R2_SAME_FD_END": park + done + "\nR2_READ_RC=0",
                "R2_R2_CHECKSUM_END": checks,
                "R2_R2_CONFORMANCE_END": "CONFORMANCE_RC=0",
                "R2_R2_READER_ABORT_END": "",
                "SPLIT_STOP_DONE": START + "\n" + ROTATE + "\n" + TERM,
            }
            if bad == "checksum":
                replies["R2_R2_CHECKSUM_END"] = checks + "\nHOSTSHARE CHECKSUM 0 1048576 /mnt/host/1MiB"
            if bad == "grant":
                replies["R2_R2_RELEASE_END"] = "R2_GRANT_RC=1"
            if bad == "stop":
                replies["SPLIT_STOP_DONE"] = replies["SPLIT_STOP_DONE"].replace("PATH_ABSENT_RC=0", "PATH_ABSENT_RC=1")
            if combined:
                replies["SPLIT_STOP_DONE"] += "HOSTSHARE F2 CONFIG_ARMED\n" * 8
            calls, report = [], {"f2": {}}

            def command(script, marker, timeout):
                self.assertTrue(0 < timeout <= 240)
                calls.append(marker)
                if marker == "R2_R2_START_END":
                    self.assertEqual("--watch-config" in script, combined)
                    self.assertNotIn("--probe", script)
                return replies[marker]

            def f2_stub(*args):
                self.assertTrue(combined)
                self.assertEqual(calls[-1], "R2_R2_CONFORMANCE_END")
                self.assertEqual(args[-1], report["f2"])
                calls.append("F2_STUB_CLOSED")

            with (patch.object(r2, "verify_conformance", return_value={"byte_cases": 288}),
                  patch("config_reload_acceptance.run", side_effect=f2_stub)):
                if bad:
                    with self.assertRaises(ValueError):
                        r2.run(command, lambda _, text: text, "/app", "/work", "/mnt/host",
                               "test", corpus, report, f2=combined)
                else:
                    r2.run(command, lambda _, text: text, "/app", "/work", "/mnt/host",
                           "test", corpus, report, f2=combined)
            self.assertEqual(calls[-1], "SPLIT_STOP_DONE")
            self.assertEqual(report["scope"], r2.SCOPE)
            self.assertEqual(tuple(report["excludes"]), r2.EXCLUDES)
            return calls, report

    def test_standalone_success(self):
        calls, report = self.exercise()
        self.assertTrue(report["normal_stop"]["passed"])
        self.assertTrue(report["checksum_1MiB"]["passed"])
        self.assertFalse(any("F2" in marker for marker in calls))

    def test_combined_lane_closes_watcher_before_term(self):
        calls, report = self.exercise(combined=True)
        self.assertEqual(calls[-2], "F2_STUB_CLOSED")
        self.assertEqual(report["f2"]["status"], "PASS")

    def test_capped_wrapper_forwards_explicit_lane(self):
        with tempfile.TemporaryDirectory() as tmp:
            shim = Path(tmp) / "python3"
            shim.write_text('#!/bin/sh\nprintf "%s\\n" "$@"\n')
            shim.chmod(0o700)
            env = {"PATH": tmp + ":" + os.environ["PATH"], "HS_SERVICE_RECEIPT": tmp + "/receipt",
                   **dict.fromkeys(("HS_ELF", "HS_IFS", "HS_DISK", "HS_BUILD_MANIFEST"), str(shim))}
            args = ["sh", str(ROOT / "tools/run-native-suite.sh"), "--stable-worker"]
            result = subprocess.check_output(args, env=env, text=True).splitlines()
            self.assertEqual(result, ["tools/r2_guarded_launch.py", tmp + "/receipt", "--stable-worker"])
            denied = subprocess.run(args + ["--with-f2"], env=env, capture_output=True, text=True)
            self.assertEqual(denied.returncode, 2)
            self.assertIn("F2 is not included", denied.stderr)
            self.assertEqual(denied.stdout, "")

    def test_checksum_mismatch_still_detaches(self):
        calls, report = self.exercise(bad="checksum")
        self.assertNotIn("checksum_1MiB", report)
        self.assertNotIn("R2_R2_CONFORMANCE_END", calls)
        self.assertTrue(report["normal_stop"]["passed"])

    def test_denied_grant_reaps_reader_before_term(self):
        calls, _ = self.exercise(bad="grant")
        self.assertEqual(calls[-2], "R2_R2_READER_ABORT_END")
        self.assertNotIn("R2_R2_SAME_FD_END", calls)

    def test_failed_cleanup_cannot_pass(self):
        _, report = self.exercise(bad="stop")
        self.assertFalse(report["normal_stop"]["passed"])

    def test_cli_rejects_before_artifact_access(self):
        env = {"PATH": os.environ["PATH"], "HS_STABLE_ADMITTED_SHA": "a" * 40}
        runner = [sys.executable, str(ROOT/"tools/run-native-suite.py")]
        base = ["--image-kind", "stock", "--run-id", "hostshare-r2", "--stock-pin", "/nonexistent", "--conformance"]
        for flags, error in (
            (["--with-f2"], "requires --stable-worker"),
            (["--stable-worker", "--with-f2"], "F2 is not included"),
            (["--stable-worker", "--split-r1"], "split R1 requires"),
            (["--stable-worker", "--midread"], "no other lane"),
        ):
            result = subprocess.run(runner+base+flags, env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 2)
            self.assertIn(error, result.stderr)

    def test_f2_paced_edit_rehearsal(self):
        for bad in (None, "early-arm", "short-quiet"):
            with self.subTest(bad=bad), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                path = root/"config.txt"
                path.write_bytes(CONFIGS[0])
                ino, now, calls, report = path.stat().st_ino, 0, [], {}
                markers = [f"HOSTSHARE F2 BASELINE crc={r2.cksum(CONFIGS[0])} bytes={len(CONFIGS[0])}"]
                markers += [f"HOSTSHARE F2 RELOAD edit={i} crc={r2.cksum(data)} bytes={len(data)}"
                            for i, data in enumerate(CONFIGS[1:], 1)]

                def call(name, script, timeout=15):
                    nonlocal now
                    calls.append(name)
                    i = CONFIGS.index(path.read_bytes())
                    self.assertEqual(path.stat().st_ino, ino)
                    now += 1
                    if name.startswith("f2-observe"):
                        return "\n".join(markers[:i+1] + ["HOSTSHARE F2 CONFIG_ARMED"] *
                                         (i+1+int(bad == "early-arm")))
                    arm = "HOSTSHARE F2 CONFIG_ARMED"
                    if name == "f2-contender":
                        return "\n".join([markers[0], arm, "F2_CONTENDER_RC=1", "F2_PRIMARY_RC=0"])
                    if name.endswith("-armed"):
                        n = 7 if name == "f2-reuse_after_close-armed" else 8
                        return "\n".join([f"HOSTSHARE F2 BASELINE crc={r2.cksum(CONFIGS[-1])} bytes={len(CONFIGS[-1])}"] + [arm]*n)
                    if name.endswith("-disconnect"):
                        return "F2_KILL_RC=0\nF2_WAIT_RC=137"
                    if name == "f2-wait":
                        self.assertEqual(i, 5)
                        now += 30 if bad is None else 0
                        return "\n".join(markers + ["HOSTSHARE F2 QUIET seconds=30", "F2_WAIT_RC=0"] + [arm]*6)
                    return ""

                args = (call, "/app", "/work", "/mnt/host", "/work/owner", root, report)
                if bad:
                    with self.assertRaises(ValueError):
                        f2_run(*args, clock=lambda: now)
                    self.assertNotEqual(report["status"], "PASS")
                    if bad == "early-arm":
                        self.assertEqual(path.read_bytes(), CONFIGS[0])
                        self.assertIn("f2-abort", calls)
                else:
                    f2_run(*args, clock=lambda: now)
                    self.assertEqual(len(report["edits"]), 5)
                    self.assertTrue(report["client_closed"])
