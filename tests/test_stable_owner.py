"""POSIX process/FD fixture only: no QNX transport or physical DMA."""
import json
import mmap
import os
import signal
import socket
import subprocess
import sys
import unittest

DEADLINE = 5
CORPUS = b"prefix/suffix"


class Link:
    def __init__(self, sock):
        self.sock = sock
        sock.settimeout(DEADLINE)
        self.reader = sock.makefile("rb")

    def send(self, *fields):
        self.sock.sendall(json.dumps(fields).encode() + b"\n")

    def recv(self):
        line = self.reader.readline(1024)
        return json.loads(line) if line else None

    def call(self, *fields):
        self.send(*fields)
        return self.recv()

    def close(self):
        self.reader.close()
        self.sock.close()


def launch(role):
    parent, child = socket.socketpair()
    with child:
        try:
            proc = subprocess.Popen(
                [sys.executable, __file__, role, str(child.fileno())],
                pass_fds=(child.fileno(),),
            )
        except BaseException:
            parent.close()
            raise
    return proc, Link(parent)


def stop(proc):
    if proc.poll() is None:
        proc.kill()
    return proc.wait(timeout=DEADLINE)


def worker(link):
    # No owner memory, client endpoint, corpus handle or device state passed.
    start = link.recv()
    if not start or start[0] != "bind":
        return
    generation = start[1]
    link.send("ready", generation, os.getpid())
    while (request := link.recv()) is not None:
        if request == ["park", generation]:
            link.send("parked", generation)
            # No further requests after acknowledging the between-RPC barrier.
            link.recv()
            return
        if request[0:2] != ["copy", generation]:
            return
        link.send("copied", generation, *request[2:])


def owner(client):
    # Anonymous mapping created here; worker launches via exec with one FD.
    with mmap.mmap(-1, len(CORPUS)) as backing:
        backing[:] = CORPUS
        offset, generation = 0, 0
        proc = rpc = None
        parked = False
        try:
            while (request := client.recv()) is not None:
                if request == ["bind"] and proc is None:
                    proc, rpc = launch("worker")
                    candidate = generation + 1
                    if rpc.call("bind", candidate) != ["ready", candidate, proc.pid]:
                        return
                    generation = candidate
                    client.send("bound", os.getpid(), proc.pid, generation)
                elif request == ["park"] and proc is not None and not parked:
                    if rpc.call("park", generation) != ["parked", generation]:
                        return
                    parked = True
                    client.send("parked", proc.pid, generation, offset)
                elif request == ["reap"] and parked:
                    status = proc.wait(timeout=DEADLINE)
                    if status != -signal.SIGKILL:
                        return
                    pid = proc.pid
                    rpc.close()
                    proc = rpc = None
                    parked = False
                    client.send("reaped", pid, status, generation, offset)
                elif (request[0] == "read" and proc is not None and not parked
                      and 0 < request[1] <= len(backing) - offset):
                    count = request[1]
                    payload = backing[offset:offset + count].hex()
                    reply = rpc.call("copy", generation, offset, payload)
                    if reply != ["copied", generation, offset, payload]:
                        return
                    client.send("data", generation, offset, payload)
                    offset += count
                elif proc is None or parked:
                    client.send("closed")
                else:
                    return
        finally:
            if rpc is not None:
                rpc.close()
                stop(proc)


class StableOwnerTests(unittest.TestCase):
    def finish_owner(self):
        # Client cleanup closes the socket first so the owner can reap its child.
        try:
            self.owner.wait(timeout=DEADLINE * 2)
        except subprocess.TimeoutExpired:
            stop(self.owner)
            raise

    def setUp(self):
        self.owner, self.client = launch("owner")
        self.addCleanup(self.finish_owner)
        self.addCleanup(self.client.close)
        tag, pid, self.worker, generation = self.client.call("bind")
        self.assertEqual((tag, pid, generation), ("bound", self.owner.pid, 1))

    def kill_parked_worker(self, pid, generation, offset):
        self.assertEqual(self.client.call("park"), ["parked", pid, generation, offset])
        self.assertEqual(self.client.call("read", 1), ["closed"])
        # This exact child remains waitable by the owner; it does not poll/reap
        # until requested. No pidfile or unrelated process selection.
        os.kill(pid, signal.SIGKILL)
        self.assertEqual(self.client.call("reap"),
                         ["reaped", pid, -signal.SIGKILL, generation, offset])
        self.assertEqual(self.client.call("read", 1), ["closed"])

    def test_replacement_serves_next_offset_on_same_client_connection(self):
        fd = self.client.sock.fileno()
        self.assertEqual(self.client.call("read", 7), ["data", 1, 0, b"prefix/".hex()])
        self.kill_parked_worker(self.worker, 1, 7)
        bound, owner_pid, next_worker, generation = self.client.call("bind")
        self.assertEqual((bound, owner_pid, generation), ("bound", self.owner.pid, 2))
        self.assertNotEqual(next_worker, self.worker)
        self.assertEqual(self.client.call("read", 6), ["data", 2, 7, b"suffix".hex()])
        self.assertEqual(self.client.sock.fileno(), fd)

    def test_owner_death_is_terminal_for_existing_connection(self):
        self.assertEqual(self.client.call("read", 7), ["data", 1, 0, b"prefix/".hex()])
        # Reap the parked worker first so the negative test leaves no orphan.
        self.kill_parked_worker(self.worker, 1, 7)
        self.assertEqual(stop(self.owner), -signal.SIGKILL)
        self.assertIsNone(self.client.recv())
        self.assertIsNone(self.client.recv())  # same connection, no restart


if __name__ == "__main__":
    with socket.socket(fileno=int(sys.argv[2])) as sock:
        link = Link(sock)
        try:
            {"owner": owner, "worker": worker}[sys.argv[1]](link)
        finally:
            link.close()
