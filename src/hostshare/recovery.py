"""Host reference model for depth-one read replay; not the QNX transport."""
from dataclasses import dataclass


@dataclass(frozen=True)
class Read:
    path: str
    offset: int
    count: int


class Recovery:
    def __init__(self):
        self.epoch = 0
        self.offset = 0
        self.pending = None
        self.online = True
        self.tag = 0
        self.active = None

    def submit(self, path, count):
        if not self.online or self.pending is not None or count <= 0:
            raise ValueError("read cannot be submitted")
        self.pending = Read(path, self.offset, count)
        return self._issue()

    def _issue(self):
        self.tag += 1
        self.active = (self.epoch, self.tag)
        return self.active, self.pending

    def backend_died(self):
        if not self.online:
            raise ValueError("already recovering")
        self.online = False
        self.active = None
        self.epoch += 1

    def recover(self, *, reset, attached, reopened):
        if self.online or not reset or not attached:
            raise ValueError("cannot reuse queue")
        if self.pending is not None and not reopened:
            raise ValueError("open path not restored")
        self.online = True
        return self._issue() if self.pending is not None else None

    def complete(self, key, payload):
        if not self.online or self.pending is None or key != self.active:
            return None
        payload = bytes(payload)
        if len(payload) > self.pending.count:
            raise ValueError("oversize reply")
        self.offset += len(payload)
        self.pending = self.active = None
        return payload
