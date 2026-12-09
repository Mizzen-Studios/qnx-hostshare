"""HostShare adapter for the shared host guard; no production overrides."""
import os
from pathlib import Path
import re
import subprocess

GUARD = ('/home/ubuntu/qnx-host/bin/qnx-host-guard',)
ATTEMPT = 'QNX_HOST_GUARD_ATTEMPT'
GUARD_SECONDS = 1800
OUTER_SECONDS = 1810  # allow the guard its full absolute reap window


def run_argv(log, argv, guard=GUARD):
    return [*guard, 'run', '--seconds', str(GUARD_SECONDS), '--log', str(log), '--', *argv]


def require(guard=GUARD):
    attempt = os.environ.get(ATTEMPT, '')
    if not re.fullmatch(r'[0-9a-f]{32}', attempt):
        raise RuntimeError('shared guard attempt missing or malformed')
    subprocess.run([*guard, 'require'], check=True, timeout=5)
    return attempt


def check_conflicts(queue=Path('/home/ubuntu/qnx-host/guest/shared/queue')):
    if subprocess.run(['pgrep', '-f', '^qemu-system-'], stdout=subprocess.DEVNULL,
                      timeout=5).returncode != 1:
        raise RuntimeError('foreign QEMU or failed process census')
    if queue.is_symlink() or any(p.name.endswith(('.sh', '.running')) for p in queue.iterdir()):
        raise RuntimeError('unverified SDK queue, pending jobs or unreconciled running markers')
