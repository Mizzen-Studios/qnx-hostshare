#!/bin/bash
# Run INSIDE the separately admitted existing licensed SDK builder.
set -euo pipefail
umask 077
: "${HS_R1_ADMITTED_SHA:?Coordinator must grant the exact source commit}"
: "${HS_R1_SDK_OWNER:?Set to admitted-builder only inside the admitted builder}"
[[ "$HS_R1_SDK_OWNER" == admitted-builder && "$HS_R1_ADMITTED_SHA" =~ ^[a-f0-9]{40}$ ]]
[[ $# == 2 ]] || { echo 'usage: build-split-r1.sh SOURCE_DIR NEW_OUTPUT_DIR' >&2; exit 2; }
src="$(realpath "$1")"; out="$(realpath -m "$2")"
[[ "$(cat "$src/R1_SOURCE_SHA")" == "$HS_R1_ADMITTED_SHA" ]]
mkdir "$out"
export HOME=/home/qnx
sdk=/home/qnx/qnx800/qnxsdp-env.sh
set +u
source "$sdk" >/dev/null
set -u
compiler="$(command -v qcc)"
{
    printf 'source_sha=%s\n' "$HS_R1_ADMITTED_SHA"
    sha256sum "$sdk" "$compiler" "$src/Makefile"
    printf 'build=make qnx QCC=qcc\n'
} > "$out/sdk-provenance.txt"
make -C "$src" qnx QCC=qcc BUILD_DIR="$out"
python3 - "$src" "$out" <<'PY'
import hashlib, json, os, sys
from pathlib import Path
src, out = map(Path, sys.argv[1:])
def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()
(out / 'build.json').write_text(json.dumps({
    'source_sha': os.environ['HS_R1_ADMITTED_SHA'],
    'elf_sha256': digest(out / 'qnx_hostshare'),
    'sdk_receipt_sha256': digest(out / 'sdk-provenance.txt'),
    'files': {str(p.relative_to(src)): digest(p)
              for d in ('core', 'native') for p in sorted((src / d).glob('*.[ch]'))},
}, indent=2) + '\n')
PY
