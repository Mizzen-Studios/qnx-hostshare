"""Host-only preflight or explicitly admitted guarded F2 stock submission."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from bounded_runner import launch
from r2_host_guard import GUARD, OUTER_SECONDS, check_conflicts, run_argv
from stable_admission import digest, validate
from stock_pin import HISTORICAL_STOCK, load_stock_pin, verify_stock_files

ROOT = Path(__file__).resolve().parents[1]
BUILD_SHA = 'cb140bc5ea7167acf04f1e4e1e025822e921a60a'
ELF_SHA = 'cc4368a973755a67013c128a4a71c456ed5cf589f0fd5e8d0efdeea88c289953'
GH = Path('/home/linuxbrew/.linuxbrew/bin/gh')
RECIPE = 'make qnx BUILD_DIR=/mnt/host/output'
ENV = ('HS_ELF', 'HS_BUILD_MANIFEST', 'HS_STABLE_ADMITTED_SHA',
       'HS_STABLE_MANIFEST_SHA256', 'HS_RECEIPT_BASE')


def verify_ci(sha, run_id):
    if not re.fullmatch(r'[1-9][0-9]{0,19}', run_id):
        raise ValueError('exact numeric host CI run ID required')
    gh = GH.resolve(strict=True)
    gh_sha256 = digest(gh.read_bytes())
    run = json.loads(subprocess.check_output(
        [str(gh), 'api', f'repos/Mizzen-Studios/qnx-hostshare/actions/runs/{run_id}'], timeout=15))
    expected = dict(id=int(run_id), head_sha=sha, status='completed', conclusion='success',
                    path='.github/workflows/host.yml', event='push')
    if any(run.get(k) != v for k, v in expected.items()):
        raise ValueError('CI is not a successful host-only push run for the admitted commit')
    return gh_sha256


def native_args(pin):
    return ['--stable-worker', '--with-f2', '--image-kind', 'stock', '--stock-pin', str(pin),
            '--run-id', 'hostshare-f2', '--conformance']


def stock_files(directory, pin):
    if not directory.is_absolute() or directory.is_symlink() or not directory.is_dir():
        raise ValueError('absolute regular stock artifact directory required')
    image, disk = (directory / name for name in ('ifs.bin', 'disk-qemu'))
    if any(p.is_symlink() or not p.is_file() for p in (image, disk)):
        raise ValueError('regular stock artifacts required')
    expected = load_stock_pin(pin)
    if expected != HISTORICAL_STOCK:
        raise ValueError('F2 requires the historical stock pin pair')
    verify_stock_files(image, disk, expected)
    return image, disk


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('stock_pin', type=Path)
    parser.add_argument('ci_run')
    parser.add_argument('--stock-dir', required=True, type=Path,
                        help='Absolute directory holding both pinned stock artifacts')
    parser.add_argument('--submit', action='store_true',
                        help='Dispatch only after separate coordinator stock admission')
    args = parser.parse_args()
    if not __debug__ or any(os.environ.get(k) for k in ('HS_LOCK', 'HS_PARENT_LEASE_PID')):
        parser.error('assertions required; raw and borrowed leases forbidden')
    env = {k: os.environ[k] for k in ENV}
    for k in ('HS_ELF', 'HS_BUILD_MANIFEST', 'HS_RECEIPT_BASE'):
        if not Path(env[k]).is_absolute():
            parser.error(f'{k} must be absolute')
    if ROOT not in Path(env['HS_RECEIPT_BASE']).resolve().parents:
        parser.error('native receipts must remain workspace-local')
    pin = args.stock_pin.absolute()
    if pin.is_symlink() or not pin.is_file():
        parser.error('regular stock pin required')
    sha = env['HS_STABLE_ADMITTED_SHA']
    manifest, elf = (Path(env[k]) for k in ('HS_BUILD_MANIFEST', 'HS_ELF'))
    validate(ROOT, sha, BUILD_SHA, manifest, env['HS_STABLE_MANIFEST_SHA256'],
             elf, ELF_SHA, recipe=RECIPE)
    gh_sha256 = verify_ci(sha, args.ci_run)
    stock_pin_sha = digest(pin.read_bytes())
    image, disk = stock_files(args.stock_dir, pin)
    env.update(HS_IFS=str(image), HS_DISK=str(disk))
    if digest(pin.read_bytes()) != stock_pin_sha:
        raise ValueError('stock pin changed during preflight')
    available = next(int(line.split()[1]) for line in Path('/proc/meminfo').read_text().splitlines()
                     if line.startswith('MemAvailable:'))
    if available < 2162688:
        raise ValueError('host headroom below 2 GiB + 64 MiB reserve')
    subprocess.run([*GUARD, 'check-idle'], check=True, timeout=5)
    check_conflicts()
    if not args.submit:
        print(json.dumps({'status': 'PREFLIGHT_READY', 'source_sha': sha, 'ci_run': args.ci_run,
                          'elf_sha256': ELF_SHA, 'gh_sha256': gh_sha256, 'dispatched': False}))
        return
    if os.environ.get('HS_F2_TARGET_ADMITTED_SHA') != sha:
        parser.error('separate coordinator F2 target admission for this exact SHA required')
    receipt = Path(os.environ['HS_SERVICE_RECEIPT']).resolve()
    if ROOT not in receipt.parents:
        parser.error('service receipt must remain workspace-local')
    env.update(HS_STABLE_BUILD_SHA=BUILD_SHA, HS_STABLE_ELF_SHA256=ELF_SHA,
               HS_F2_STOCK_PIN_SHA=stock_pin_sha, HS_F2_CI_RUN=args.ci_run, HS_F2_TARGET_ADMITTED_SHA=sha)
    command = run_argv(receipt / 'guard-private.log',
                       [sys.executable, 'tools/run-native-suite.py', *native_args(pin)])
    print(json.dumps({'status': 'submitted', 'unit': launch(receipt, OUTER_SECONDS, command, env, cwd=ROOT)}))


if __name__ == '__main__':
    main()
