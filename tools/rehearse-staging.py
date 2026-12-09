"""Host pipe rehearsal of the actual HostShare exchange/od callbacks; no guest."""
import argparse
import ast
import hashlib
import os
from pathlib import Path
import select
import subprocess
import tempfile
import time
from types import SimpleNamespace
import uuid

from bounded_runner import put
import boot_runtime
from recording_transport import match_lines
from stable_admission import remaining
from serial_readback import parse_readback, transfer


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('elf', type=Path)
    p.add_argument('sha256')
    p.add_argument('receipt', type=Path)
    args = p.parse_args()
    os.umask(0o077)
    args.receipt.mkdir(mode=0o700, parents=True, exist_ok=False)
    payload = args.elf.read_bytes()
    if not payload.startswith(b'\x7fELF') or hashlib.sha256(payload).hexdigest() != args.sha256:
        raise ValueError('not the pinned retained ELF')
    tree = ast.parse(Path(__file__).with_name('run-native-suite.py').read_text())
    functions = [n for n in ast.walk(tree) if isinstance(n, ast.FunctionDef)
                 and n.name in ('exchange', 'command', 'readback', 'stage', 'send')]
    assert len(functions) == 5
    # Exercise the exact production path grammar and wire length; map the
    # guest sandbox directory to an equally long private host directory.
    destination = '/data/hs-' + uuid.uuid4().hex + '/hostshare'
    local = Path(tempfile.mkdtemp(prefix='hs-rehearse-' + 'x' * 16, dir='/tmp'))
    path = local / 'hostshare'
    guest_wire, host_wire = destination.encode(), str(path).encode()
    assert len(guest_wire) == len(host_wire)
    serial = bytearray()
    started = time.monotonic()
    report = {'status': 'FAILED', 'scope': 'HOST_PIPE_NOT_QNX'}
    with (args.receipt / 'events.jsonl').open('x') as log, subprocess.Popen(
            ['/bin/sh'], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT) as child:
        import json

        def event(item):
            log.write(json.dumps(item) + '\n')
            log.flush()
            os.fsync(log.fileno())

        def drain(timeout=.05):
            if select.select([child.stdout], [], [], timeout)[0]:
                b = os.read(child.stdout.fileno(), 65536)
                if not b:
                    raise RuntimeError('host shell exited')
                serial.extend(b)

        def until(marker, timeout, start):
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                drain(min(.05, max(0, deadline - time.monotonic())))
                if marker in match_lines(bytes(serial[start:])):
                    return bytes(serial[start:]).decode('ascii')
            raise TimeoutError('host shell deadline')

        scope = dict(globals(), r=child, event=event, until=until, drain=drain, serial=serial,
                     o=SimpleNamespace(stable_worker=True), binary_window=None, staging=False, limit=lambda seconds: seconds)
        exec(compile(ast.Module(body=functions, type_ignores=[]), '<host callbacks>', 'exec'), scope)
        send = scope['send']

        def map_send(wire, deadline):
            return send(wire.replace(guest_wire, host_wire), deadline)

        scope['send'] = map_send
        try:
            report.update(scope['stage'](payload, destination, 900))
            if hashlib.sha256(path.read_bytes()).hexdigest() != args.sha256:
                raise RuntimeError('independent file hash mismatch')
            report['status'] = 'VERIFIED'
        finally:
            child.terminate()
            try:
                child.wait(3)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()
            path.unlink(missing_ok=True)
            local.rmdir()
            report['seconds'] = round(time.monotonic() - started, 3)
            put(args.receipt / 'result.json', report)


if __name__ == '__main__':
    main()
