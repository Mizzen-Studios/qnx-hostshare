import random
import unittest
from hostshare.recovery import Recovery


class RecoveryModel(unittest.TestCase):
    def test_replay_exact_bytes_and_reject_stale_epochs(self):
        model = Recovery()
        corpus = random.Random(8451).randbytes(1024 * 1024)
        actual = bytearray()
        for offset in range(0, len(corpus), 4096):
            old, read = model.submit("config.bin", 4096)
            self.assertEqual(read.offset, offset)
            data = corpus[offset:offset + read.count]
            for _ in range(2 if offset < 40960 else 0):
                model.backend_died()
                self.assertIsNone(model.complete(old, data))
                with self.assertRaises(ValueError):
                    model.recover(reset=False, attached=True, reopened=True)
                with self.assertRaises(ValueError):
                    model.recover(reset=True, attached=True, reopened=False)
                key, replay = model.recover(reset=True, attached=True, reopened=True)
                self.assertEqual(replay, read)
                self.assertIsNone(model.complete(old, data))
                old = key
            actual.extend(model.complete(old, data))
            self.assertIsNone(model.complete(old, data))
        self.assertEqual(model.epoch, 20)
        self.assertEqual(bytes(actual), corpus)

    def test_idle_death_fences_new_reads_until_attach(self):
        model = Recovery()
        model.backend_died()
        with self.assertRaises(ValueError):
            model.submit("config.bin", 1)
        self.assertIsNone(model.recover(reset=True, attached=True, reopened=False))
        key, read = model.submit("config.bin", 1)
        self.assertEqual(read.offset, 0)
        self.assertEqual(model.complete(key, b"a"), b"a")

    def test_completion_snapshots_mutable_reply(self):
        model = Recovery()
        key, _ = model.submit("config.bin", 3)
        buffer = bytearray(b"abc")
        result = model.complete(key, buffer)
        buffer[:] = b"xyz"
        self.assertEqual(result, b"abc")
        self.assertIsInstance(result, bytes)
        self.assertEqual(model.offset, 3)
