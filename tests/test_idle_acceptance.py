import os
from pathlib import Path
import select
import signal
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
from unittest.mock import patch

from hostshare.idle_acceptance import IdleGate, same_open_reader


PROOF = {
    "idle": dict(submitted=31, device_used=31, consumed=31, pending=0,
                 reader_parked=True, backend_parked=True, admissions_closed=True,
                 frontend=11, worker=12, epoch=1),
    "reaped": dict(waiter=10, worker=12, signal=signal.SIGKILL, barrier_held=True),
    "pci": dict(owner=10, exclusive=True, pci_id="test-bdf", dma_extent=(8192, 16384),
                continuous_hold=True),
    "irq": dict(owner=10, old_irq_detached=True),
    "reset": dict(owner=10, device_status=0, queue_enabled=False, bus_master=False),
    "replacement": dict(owner=10, frontend=11, worker=13, epoch=2, authenticated=True,
                        version=True, attach=True, barrier_held=True),
}


def gate():
    return IdleGate(10, 11, 12, 1, "test-bdf", (8192, 16384))


def pipe(stack):
    r, w = os.pipe()
    stack.callback(os.close, r)
    stack.callback(os.close, w)
    return r, w


class IdleAcceptanceTests(unittest.TestCase):
    def test_missing_each_proof_is_terminal(self):
        for stage, proof in PROOF.items():
            for key in proof:
                with self.subTest(stage=stage, absent=key):
                    model = gate()
                    for name, evidence in PROOF.items():
                        if name == stage:
                            incomplete = dict(evidence)
                            del incomplete[key]
                            self.assertFalse(model.observe(name, "attempt", **incomplete))
                            self.assertFalse(model.observe(name, "attempt", **evidence))
                            self.assertFalse(model.release(-1))
                            break
                        self.assertTrue(model.observe(name, "attempt", **evidence))

    def test_wrong_observations(self):
        for stage, field, value in (
            ("idle", "pending", 1), ("idle", "device_used", 30),
            ("reaped", "worker", 99), ("reaped", "signal", signal.SIGTERM),
            ("pci", "dma_extent", (4096, 16384)), ("irq", "old_irq_detached", False),
            ("reset", "device_status", 1), ("reset", "device_status", False), ("reset", "queue_enabled", True),
            ("reset", "bus_master", True), ("replacement", "frontend", 99),
            ("replacement", "worker", 12), ("replacement", "epoch", 1),
        ):
            with self.subTest(stage=stage, field=field):
                model = gate()
                for name, evidence in PROOF.items():
                    if name == stage:
                        self.assertFalse(model.observe(name, "attempt", **(evidence | {field: value})))
                        self.assertFalse(model.release(-1))
                        break
                    self.assertTrue(model.observe(name, "attempt", **evidence))

    def test_rejects_stale_or_out_of_order_observations(self):
        model = gate()
        self.assertFalse(model.observe("reaped", "attempt", **PROOF["reaped"]))
        self.assertFalse(model.release(-1))
        model = gate()
        self.assertTrue(model.observe("idle", "attempt", **PROOF["idle"]))
        self.assertFalse(model.observe("reaped", "stale", **PROOF["reaped"]))
        self.assertFalse(model.release(-1))

    def test_same_open_file_after_name_replaced(self):
        with tempfile.TemporaryDirectory() as directory, ExitStack() as stack:
            path = Path(directory) / "data"
            path.write_bytes(b"startnext")
            ready_r, ready_w = pipe(stack)
            grant_r, grant_w = pipe(stack)
            with ThreadPoolExecutor(1) as worker:
                result = worker.submit(same_open_reader, path, b"start", b"next",
                                       ready_w, grant_r, 3)
                self.assertTrue(select.select([ready_r], [], [], 3)[0])
                self.assertEqual(os.read(ready_r, 1), b"R")
                self.assertFalse(result.done())
                other = path.with_suffix(".replacement")
                other.write_bytes(b"startFAIL")
                other.replace(path)
                model = gate()
                for stage, proof in PROOF.items():
                    self.assertTrue(model.observe(stage, "attempt", **proof))
                self.assertTrue(model.release(grant_w))
                self.assertFalse(model.release(grant_w))
                self.assertTrue(result.result(timeout=3))

    def test_no_suffix_read_on_denied_or_missing_grant(self):
        for grant in (None, b"X", b""):
            with self.subTest(grant=grant), tempfile.NamedTemporaryFile() as fixture, ExitStack() as stack:
                fixture.write(b"startnext")
                fixture.flush()
                _, ready_w = pipe(stack)
                grant_r, grant_w = os.pipe()
                stack.callback(os.close, grant_r)
                if grant is not None:
                    os.write(grant_w, grant)
                    os.close(grant_w)
                else:
                    stack.callback(os.close, grant_w)
                with patch("hostshare.idle_acceptance.os.read", wraps=os.read) as read:
                    self.assertFalse(same_open_reader(fixture.name, b"start", b"next",
                                                     ready_w, grant_r, 0.01))
                self.assertEqual(sum(args[0] != grant_r for args, _ in read.call_args_list), 1)
