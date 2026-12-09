"""Host-side validation for independently admitted runner and retained build."""
import hashlib
import json
import re
import subprocess
from pathlib import Path

from stock_pin import _unique

PHASE_SECONDS = dict(preflight=90, startup=180, staging=900, acceptance=550)
GUEST_TEARDOWN = 40
HOST_TEARDOWN = 40
SERVICE_SECONDS = sum(PHASE_SECONDS.values()) + GUEST_TEARDOWN + HOST_TEARDOWN


def git(root, *args):
    return subprocess.check_output(['git', *args], cwd=root)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read_pinned(path, pin):
    if not re.fullmatch(r'[0-9a-f]{64}', pin) or path.is_symlink() or not path.is_file():
        raise ValueError('invalid artifact path/pin')
    data = path.read_bytes()
    if digest(data) != pin:
        raise ValueError('artifact digest mismatch')
    return data


def validate(root, runner_sha, build_sha, manifest_path, manifest_pin, elf_path, elf_pin, *, recipe="make qnx QCC=qcc"):
    for sha in (runner_sha, build_sha):
        if not re.fullmatch(r'[0-9a-f]{40}', sha) or git(root, 'rev-parse', sha+'^{commit}').decode().strip() != sha:
            raise ValueError('exact commit SHA required')
    if git(root, 'rev-parse', 'HEAD').decode().strip() != runner_sha or git(root, 'status', '--porcelain'):
        raise ValueError('runner must be the admitted clean checkout')
    build = json.loads(read_pinned(manifest_path, manifest_pin), object_pairs_hook=_unique)
    payload = read_pinned(elf_path, elf_pin)
    if not payload.startswith(b'\x7fELF') or build['elf_sha256'] != elf_pin or build['source_sha'] != build_sha:
        raise ValueError('retained ELF/manifest/build SHA mismatch')
    names = {str(p.relative_to(root)) for directory in ('core', 'native')
             for p in (root / directory).glob('*.[ch]')}
    for sha in (runner_sha, build_sha):
        tracked = git(root, 'ls-tree', '-r', '--name-only', '-z', sha, '--', 'core', 'native').decode().split('\0')
        if names != {name for name in tracked if re.fullmatch(r'(core|native)/[^/]+\.[ch]', name)}:
            raise ValueError('build input inventory differs')
    if names != build['files'].keys():
        raise ValueError('manifest input inventory differs')
    for name in sorted(names | {'Makefile'}):
        path = root / name
        current = path.read_bytes()
        if path.is_symlink() or any(git(root, 'show', f'{sha}:{name}') != current for sha in (runner_sha, build_sha)):
            raise ValueError('build input differs: '+name)
        if name != 'Makefile' and build['files'][name] != digest(current):
            raise ValueError('manifest build input mismatch: '+name)
    provenance = read_pinned(manifest_path.with_name('sdk-provenance.txt'), build['sdk_receipt_sha256'])
    lines = provenance.decode().splitlines()
    if (len(lines) != 5 or lines[0] != 'source_sha='+build_sha or lines[4] != 'build='+recipe
            or any(not re.fullmatch(r'[0-9a-f]{64}  .+', line) for line in lines[1:4])
            or lines[3][:64] != digest((root/'Makefile').read_bytes())
            or Path(lines[3][66:]).name != 'Makefile'):
        raise ValueError('SDK provenance does not bind build commit, command and Makefile')
    return build, payload


def new_attempt(base, unit, *, f2=False):
    match = re.fullmatch(r'qnx-run-([0-9a-f]{32})\.service', unit)
    if not match:
        raise ValueError('invalid detached unit')
    token = match[1]
    out = base / (('hostshare-f2-' if f2 else 'hostshare-r2-')+token)
    out.mkdir(parents=True, exist_ok=False)
    return out, '/data/hs-'+token


def remaining(deadline, now):
    if now >= deadline:
        raise TimeoutError('phase deadline exhausted')
    return deadline - now
