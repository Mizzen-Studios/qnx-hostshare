"""Rehearse capped HostShare guard custody with inert children and fixture state."""
import argparse
import fcntl
import os
from pathlib import Path
import signal
import stat
import subprocess
import sys
import time

from bounded_runner import collect, launch, put, read
from r2_host_guard import ATTEMPT, OUTER_SECONDS, require, run_argv


def worker(prefix, receipt):
    token = require(prefix)
    start = read(receipt / 'started.json')
    cg = Path('/sys/fs/cgroup') / start['cgroup'].lstrip('/')
    assert Path('/proc/self/cgroup').read_text().strip() == '0::' + start['cgroup']
    assert os.getpriority(os.PRIO_PROCESS, 0) >= 15
    assert [(cg / k).read_text().strip() for k in ('cpu.max', 'memory.max', 'memory.swap.max')] == [
        '100000 100000', '2147483648', '0']
    put(receipt / 'fixture.json', {'attempt': token, 'pid': os.getpid()})
    while not (receipt / 'finish').exists():
        time.sleep(.05)
    assert require(prefix) == token


def wait(fn):
    end = time.monotonic() + 15
    while time.monotonic() < end:
        result = fn()
        if result:
            return result
        time.sleep(.05)
    raise TimeoutError('fixture evidence did not settle')


def rehearse(source, root):
    if not __debug__:
        raise RuntimeError('fixture assertions required')
    root = root.resolve()
    if root.is_relative_to(Path('/home/ubuntu/qnx-host').resolve()):
        raise ValueError('fixture must not be in the shared host directory')
    root.mkdir(mode=0o700)
    script, lock, state = (root / name for name in ('guard.py', 'lock', 'state'))
    script.write_bytes(source.read_bytes())
    lock.touch(exist_ok=False)
    state.mkdir(mode=0o700)
    prefix = [sys.executable, str(script), '--fixture-lock', str(lock), '--fixture-state', str(state)]
    subprocess.run(prefix + ['bootstrap-fixture'], check=True)
    for scenario in ('complete', 'guardian-killed'):
        receipt = root / scenario
        log = receipt / 'guard-private.log'
        cmd = run_argv(log, [sys.executable, str(Path(__file__).resolve()), '_worker', str(receipt), *prefix], prefix)
        unit = launch(receipt, OUTER_SECONDS, cmd)
        try:
            fixture = wait(lambda: read(receipt / 'fixture.json') if (receipt / 'fixture.json').exists() else None)
            claim = read(state / 'guard.json')
            assert fixture['attempt'] == claim['attempt']
            assert stat.S_IMODE(log.stat().st_mode) == 0o600
            contender = run_argv(root / (scenario + '-contender.log'), ['/bin/false'], prefix)
            assert subprocess.run(contender, timeout=5).returncode == 75
            copied_env = os.environ | {ATTEMPT: fixture['attempt']}
            assert subprocess.run(prefix + ['require'], env=copied_env, timeout=5).returncode == 75
            if scenario == 'guardian-killed':
                os.kill(claim['guardian_pid'], signal.SIGKILL)
                with lock.open() as probe:
                    def raw_free():
                        try:
                            fcntl.flock(probe, fcntl.LOCK_EX | fcntl.LOCK_NB)
                        except BlockingIOError:
                            return False
                        return True
                    wait(raw_free)
                assert subprocess.run(run_argv(root / 'unresolved-contender.log', ['/bin/false'], prefix),
                                      timeout=5).returncode == 75
            else:
                (receipt / 'finish').touch()
            reap = wait(lambda: collect(receipt))
            assert reap['subtree_empty'] and not Path('/proc', str(fixture['pid'])).exists()
            if scenario == 'complete':
                assert reap['terminal']['EXIT_STATUS'] == '0'
                assert read(state / (claim['attempt'] + '.json')) == {
                    'claim': claim, 'verdict': 'reaped', 'status': 0}
                assert read(state / 'guard.json')['state'] == 'idle'
            else:
                assert reap['terminal']['EXIT_STATUS'] == '76'
                assert read(state / 'guard.json') == claim
                assert not (state / (claim['attempt'] + '.json')).exists()
            print(scenario + ': fixture verified')
        finally:
            subprocess.run(['systemctl', '--user', 'stop', unit], check=False, timeout=15)


if __name__ == '__main__':
    if sys.argv[1:2] == ['_worker']:
        worker(sys.argv[3:], Path(sys.argv[2]))
    else:
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument('guard_source', type=Path)
        parser.add_argument('fresh_fixture_dir', type=Path)
        opts = parser.parse_args()
        rehearse(opts.guard_source, opts.fresh_fixture_dir)
