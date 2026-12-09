"""Submit the guard and its entire descendant tree to the capped service."""
import json
import os
from pathlib import Path
import sys

from bounded_runner import launch
from r2_host_guard import GUARD, OUTER_SECONDS, run_argv


def main():
    if any(arg == '--with-f2' or arg.startswith('--with-f2=') for arg in sys.argv[2:]):
        raise SystemExit('F2 is not included in this stable-worker runner')
    receipt = Path(sys.argv[1]).resolve()
    if not os.access(GUARD[0], os.X_OK):
        raise SystemExit('shared guard missing or not executable; no dispatch')
    if os.environ.get('HS_LOCK') or os.environ.get('HS_PARENT_LEASE_PID'):
        raise SystemExit('raw or borrowed lease arguments are not supported')
    env = {k: v for k, v in os.environ.items() if k.startswith('HS_')}
    command = run_argv(receipt / 'guard-private.log',
                       [sys.executable, 'tools/run-native-suite.py', *sys.argv[2:]])
    unit = launch(receipt, OUTER_SECONDS, command, env)
    print(json.dumps({'status': 'submitted', 'unit': unit, 'receipt': str(receipt)}))


if __name__ == '__main__':
    main()
