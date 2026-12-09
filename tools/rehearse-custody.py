"""Linux/systemd-only proof using a new fixture flock and simulated guests."""
import fcntl
import os
from pathlib import Path
import signal
import subprocess
import sys
import time

from bounded_runner import CGROUP, collect, launch, put, read, retain_lock


def worker():
    receipt = Path(os.environ['BOUNDED_RECEIPT'])
    with (receipt/'test-flock').open('x') as lock:
        retain_lock(lock, receipt)
        # Neither simulated guest receives a lock FD. Only the manager can
        # retain it after this launcher is killed.
        guest = subprocess.Popen([sys.executable, __file__, '_guest', str(receipt)])
        guest.wait()


def guest(receipt):
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    child = subprocess.Popen(['/bin/sleep', '90'])
    put(receipt/'simulated.json', {'guest': os.getpid(), 'descendant': child.pid})
    child.wait()


def locked(path):
    with path.open('r+') as probe:
        try:
            fcntl.flock(probe, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return True
        return False


def until(fn, seconds):
    end = time.monotonic()+seconds
    while time.monotonic() < end:
        if result := fn():
            return result
        time.sleep(.02)
    raise TimeoutError('custody rehearsal deadline')


def rehearse(receipt):
    launch(receipt, 15, [sys.executable, str(Path(__file__).resolve()), '_worker'], custody=True)
    simulated = until(lambda: read(receipt/'simulated.json') if (receipt/'simulated.json').exists() else None, 8)
    started = read(receipt/'started.json')
    lockfile = receipt/'test-flock'
    assert locked(lockfile)
    # SIGSTOP keeps the guest alive even if TERM disposition changes.
    os.kill(simulated['guest'], signal.SIGSTOP)
    os.kill(started['pid'], signal.SIGKILL)
    cg = CGROUP/started['cgroup'].lstrip('/')
    samples = 0

    def empty():
        nonlocal samples
        # Probe first: if ever free, cgroup must already be empty (before
        # collection). A populated subtree includes ExecStopPost if running.
        held = locked(lockfile)
        try:
            populated = 'populated 1' in (cg/'cgroup.events').read_text().splitlines()
        except FileNotFoundError:
            populated = False
        if populated:
            assert held, 'flock escaped while subtree populated'
            samples += 1
        return not populated

    until(empty, 35)
    assert samples > 0 and all(not Path('/proc', str(pid), 'stat').exists() or
                               Path('/proc', str(pid), 'stat').read_text().rsplit(')', 1)[1].split()[0] == 'Z'
                               for pid in simulated.values())
    result = until(lambda: collect(receipt), 8)
    assert result['lease_store_empty_after_reap'] and result['terminal']['EXIT_STATUS'] == 'KILL'
    assert not locked(lockfile)
    report = {'scope': 'HOST_SIMULATED_ONLY', 'status': 'VERIFIED', 'held_samples': samples,
              'launcher_sigkill': True, 'empty_subtree': True, 'fixture_reacquired': True}
    put(receipt/'proof.json', report)
    print(report)


if __name__ == '__main__':
    if sys.argv[1] == '_worker':
        worker()
    elif sys.argv[1] == '_guest':
        guest(Path(sys.argv[2]))
    else:
        rehearse(Path(sys.argv[1]).resolve())
