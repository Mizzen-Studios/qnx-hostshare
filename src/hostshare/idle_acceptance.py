"""Host-only model of the bounded between-RPC acceptance gate.

Inputs are observations in a test, not authenticated QNX evidence. This
module cannot signal a worker, reset a device, or authorize DMA reuse.
"""
import os
import select
import signal


class IdleGate:
    """One-shot controller model; any missing proof poisons this attempt."""

    stages = (
        "idle", "reaped", "pci", "irq", "reset", "replacement",
    )

    def __init__(self, supervisor, frontend, worker, epoch, pci_id, dma_extent):
        if (len({supervisor, frontend, worker}) != 3
                or not all(type(n) is int and n > 0 for n in (supervisor, frontend, worker, epoch))
                or not pci_id or not dma_extent):
            raise ValueError("missing or invalid baseline identity")
        self.baseline = (supervisor, frontend, worker, epoch, pci_id, dma_extent)
        self._step = 0
        self._token = None
        self._failed = False

    def observe(self, stage, token, **proof):
        supervisor, frontend, worker, epoch, pci_id, extent = self.baseline
        if stage == "idle":
            counters = [proof.get(k) for k in ("submitted", "device_used", "consumed")]
            valid = (
                all(type(n) is int and 0 <= n <= 65535 for n in counters)
                and counters[0] == counters[1] == counters[2]
                and type(proof.get("pending")) is int and proof["pending"] == 0
                and proof.get("backend_parked") is True
                and proof.get("reader_parked") is True
                and proof.get("admissions_closed") is True
                and proof.get("frontend") == frontend and proof.get("worker") == worker
                and proof.get("epoch") == epoch
            )
        elif stage == "reaped":
            valid = (
                proof.get("waiter") == supervisor and proof.get("worker") == worker
                and proof.get("signal") == signal.SIGKILL
                and proof.get("barrier_held") is True
            )
        elif stage == "pci":
            valid = (
                proof.get("owner") == supervisor and proof.get("exclusive") is True
                and proof.get("pci_id") == pci_id and proof.get("dma_extent") == extent
                and proof.get("continuous_hold") is True
            )
        elif stage == "irq":
            valid = proof.get("owner") == supervisor and proof.get("old_irq_detached") is True
        elif stage == "reset":
            valid = (
                proof.get("owner") == supervisor and type(proof.get("device_status")) is int
                and proof["device_status"] == 0
                and proof.get("queue_enabled") is False and proof.get("bus_master") is False
            )
        elif stage == "replacement":
            new_worker = proof.get("worker")
            valid = (
                proof.get("owner") == supervisor and proof.get("frontend") == frontend
                and type(new_worker) is int and new_worker > 0
                and new_worker not in (supervisor, frontend, worker)
                and proof.get("epoch") == epoch + 1
                and all(proof.get(k) is True for k in (
                    "authenticated", "version", "attach", "barrier_held",
                ))
            )
        else:
            valid = False
        if (self._failed or self._step == len(self.stages)
                or stage != self.stages[self._step] or not token
                or (self._step and token != self._token) or not valid):
            self._failed = True
            return False
        self._token = token
        self._step += 1
        return True

    def release(self, pipe):
        """Send exactly one grant; close/abort remains the caller's job."""
        admitted = not self._failed and self._step == len(self.stages)
        self._failed = True  # also consume on write error
        if not admitted:
            return False
        return os.write(pipe, b"G") == 1


def same_open_reader(path, prefix, suffix, ready_pipe, grant_pipe, timeout):
    """Exercise two exact, sequential reads on one FD, no seek/reopen/retry.

    Prefix and suffix must come from the independent fixture, not the mount.
    The controller must dedicate both control pipes to this single reader.
    A false result (or an exception) is a failed attempt; no further reads.
    """
    if not prefix or not suffix or timeout <= 0:
        raise ValueError("need nonempty expectations and positive grant timeout")
    fd = os.open(path, os.O_RDONLY)
    try:
        if os.read(fd, len(prefix)) != prefix:
            return False
        if os.write(ready_pipe, b"R") != 1:
            return False
        readable, _, _ = select.select([grant_pipe], [], [], timeout)
        if not readable or os.read(grant_pipe, 1) != b"G":
            return False
        return os.read(fd, len(suffix)) == suffix
    finally:
        os.close(fd)
