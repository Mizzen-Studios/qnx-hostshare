from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class DevLoopClient(unittest.TestCase):
    def test_raw_mode_emits_only_input_bytes(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / "client"
            data = Path(directory) / "input"
            data.write_bytes(b"a\x00\xffz")
            subprocess.run(["cc", str(ROOT / "examples/developer-loop.c"), "-o", str(exe)], check=True)
            self.assertEqual(subprocess.check_output([exe, "--raw", data]), data.read_bytes())

    @unittest.skipUnless(Path("/dev/full").exists(), "needs a failing output sink")
    def test_buffered_output_failure_is_not_success(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / "client"
            data = Path(directory) / "input"
            data.write_bytes(b"tiny input\n")
            subprocess.run(["cc", str(ROOT / "examples/developer-loop.c"), "-o", str(exe)], check=True)
            self.assertEqual(subprocess.check_output([exe, data]),
                             b"HOSTSHARE_DEVLOOP_BEGIN\ntiny input\nHOSTSHARE_DEVLOOP_END\n")
            with open("/dev/full", "wb") as sink:
                self.assertEqual(subprocess.run([exe, data], stdout=sink).returncode, 4)
