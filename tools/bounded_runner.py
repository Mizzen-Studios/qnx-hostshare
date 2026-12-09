"""Detached, capped user service with durable metadata and external reap proof."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import uuid

CGROUP = Path('/sys/fs/cgroup')


def put(path, value):
    tmp = path.with_name('.' + path.name + '-' + uuid.uuid4().hex)
    with tmp.open('x') as stream:
        json.dump(value, stream)
        stream.write('\n')
        stream.flush()
        os.fsync(stream.fileno())
    tmp.replace(path)
    fd = os.open(path.parent, os.O_DIRECTORY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def read(path):
    return json.loads(path.read_text())


def launch(receipt, seconds, argv, env=None, cwd=None):
    receipt = receipt.resolve()
    cwd = Path(cwd or Path.cwd()).resolve()
    if not argv or not 1 <= seconds <= 1800:
        raise ValueError('expected command and runtime bound of 1–1800 seconds')
    os.umask(0o077)
    receipt.mkdir(mode=0o700, parents=True, exist_ok=False)
    unit = 'qnx-run-' + uuid.uuid4().hex + '.service'
    put(receipt / 'request.json', {'unit': unit, 'runtime_seconds': seconds})
    put(receipt / 'command-private.json', {'argv': argv, 'env': env or {}})
    entry = [sys.executable, str(Path(__file__).resolve())]
    # ExecStopPost is parsed by systemd, NOT by a shell.
    def quote(s):
        if any(ord(c) < 32 for c in s):
            raise ValueError('control character in service path')
        return '"' + s.replace('\\', '\\\\').replace('"', '\\"').replace('%', '%%').replace('$', '$$') + '"'
    stop = ' '.join(map(quote, [*entry, '_stop', str(receipt)]))
    cmd = ['systemd-run', '--user', '--quiet', '--unit=' + unit,
           '--working-directory=' + str(cwd).replace('%', '%%'), '--expand-environment=no',
           '-p', 'Type=exec', '-p', 'Restart=no', '-p', 'KillMode=control-group',
           '-p', 'SendSIGKILL=yes', '-p', 'TimeoutStartSec=15s',
           '-p', 'TimeoutStopSec=10s', '-p', f'RuntimeMaxSec={seconds}s',
           '-p', 'CPUQuota=100%', '-p', 'MemoryMax=2G', '-p', 'MemorySwapMax=0',
           '-p', 'Nice=15', '-p', 'UMask=0077', '-p', 'StandardInput=null',
           '-p', 'StandardOutput=null',
           '-p', 'StandardError=append:' + str(receipt / 'stderr-private.log').replace('%', '%%'),
           '-p', 'ExecStopPost=' + stop, '--', *entry, '_run', str(receipt)]
    try:
        outcome = subprocess.run(cmd, capture_output=True, text=True, timeout=25)
    except subprocess.TimeoutExpired:
        put(receipt / 'launch.json', {'status': 'UNCONFIRMED'})
        raise
    put(receipt / 'launch.json', {'returncode': outcome.returncode, 'stderr': outcome.stderr})
    outcome.check_returncode()
    return unit


def worker(receipt):
    unit = read(receipt / 'request.json')['unit']
    rel = next(x[3:] for x in Path('/proc/self/cgroup').read_text().splitlines()
               if x.startswith('0::'))
    if not rel.startswith('/') or Path(rel).name != unit:
        raise RuntimeError('runner outside requested service subtree')
    events = (CGROUP / rel.lstrip('/') / 'cgroup.events').read_text().splitlines()
    if 'populated 1' not in events:
        raise RuntimeError('service subtree was not observed populated')
    put(receipt / 'started.json', {'cgroup': rel, 'populated': True, 'pid': os.getpid()})
    launch_config = read(receipt / 'command-private.json')
    argv = launch_config['argv']
    os.execvpe(argv[0], argv, os.environ | launch_config['env'])


def stopped(receipt):
    values = {k: os.environ.get(k) for k in ('SERVICE_RESULT', 'EXIT_CODE', 'EXIT_STATUS')}
    put(receipt / 'terminal.json', values)


def collect(receipt):
    if (receipt / 'reaped.json').is_file():
        return read(receipt / 'reaped.json')
    req = read(receipt / 'request.json')
    start_file, end_file = receipt / 'started.json', receipt / 'terminal.json'
    if not start_file.is_file() or not end_file.is_file():
        return None
    start = read(start_file)
    rel = Path(start['cgroup'])
    if not rel.is_absolute() or '..' in rel.parts or rel.name != req['unit'] or not start['populated']:
        raise ValueError('invalid captured cgroup')
    path = CGROUP / rel.relative_to('/')
    try:
        events = (path / 'cgroup.events').read_text().splitlines()
    except FileNotFoundError:
        if path.exists():
            return None
        # A previously populated cgroup was removed by the kernel/manager.
        basis = 'captured-cgroup-removed'
    else:
        if 'populated 0' not in events:
            return None
        basis = 'cgroup.events-populated-0'
    result = {'unit': req['unit'], 'terminal': read(end_file), 'subtree_empty': True,
              'basis': basis}
    put(receipt / 'reaped.json', result)
    return result


def main():
    if len(sys.argv) == 3 and sys.argv[1] in ('_run', '_stop'):
        return (worker if sys.argv[1] == '_run' else stopped)(Path(sys.argv[2]))
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('launch', 'collect'))
    parser.add_argument('receipt', type=Path)
    parser.add_argument('--seconds', type=int, default=1800)
    parser.add_argument('--wait', type=int, default=0)
    parser.add_argument('--forward-prefix', choices=('HS_',))
    args = sys.argv[1:]
    try:
        end = args.index('--')
    except ValueError:
        end = len(args)
    command = args[end+1:]
    opts = parser.parse_intermixed_args(args[:end])
    if opts.action == 'launch':
        # Native handoff needs to own its lease within the detached subtree.
        if opts.forward_prefix and os.environ.get('HS_PARENT_LEASE_PID'):
            parser.error('detached HostShare must own its lease, not borrow a parent lease')
        env = {k: v for k, v in os.environ.items()
               if opts.forward_prefix and k.startswith(opts.forward_prefix)}
        unit = launch(opts.receipt, opts.seconds, command, env)
        print(json.dumps({'status': 'submitted', 'unit': unit, 'receipt': str(opts.receipt)}))
    else:
        deadline = time.monotonic() + opts.wait
        while True:
            if (result := collect(opts.receipt)) is not None:
                print(json.dumps(result))
                return 0 if result['terminal'] == {
                    'SERVICE_RESULT': 'success', 'EXIT_CODE': 'exited', 'EXIT_STATUS': '0'} else 1
            if time.monotonic() >= deadline:
                print('Terminal state and subtree emptiness not yet verified', file=sys.stderr)
                return 2
            time.sleep(0.2)


if __name__ == '__main__':
    sys.exit(main())
