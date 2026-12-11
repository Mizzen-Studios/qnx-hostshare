import importlib
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
build = importlib.import_module("dev-loop").build


class DevLoopOutput(unittest.TestCase):
    def test_refuses_in_tree_symlink_before_build(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as directory:
            base = Path(directory)
            target = base / "actual"
            target.mkdir()
            link = base / "alias"
            link.symlink_to(target, target_is_directory=True)
            with self.assertRaisesRegex(ValueError, "nonsymlink"):
                build(link / "new", host_test=True)
            self.assertFalse((target / "new").exists())
