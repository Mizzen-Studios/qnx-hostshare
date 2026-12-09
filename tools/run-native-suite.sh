#!/bin/sh
# Only stock R2 is eligible for the reviewed shared-guard path.
set -eu
stable=no
for arg do
    case "$arg" in
        --stable-worker) stable=yes ;;
        --with-f2) echo 'F2 is not included in this stable-worker runner' >&2; exit 2 ;;
    esac
done
[ "$stable" = yes ] || { echo 'Legacy native lanes are frozen during guard cutover' >&2; exit 2; }
: "${HS_ELF:?Set HS_ELF to the externally built QNX executable}"
: "${HS_IFS:?Set HS_IFS to the existing authorized IFS}"
: "${HS_DISK:?Set HS_DISK to the existing authorized data disk}"
: "${HS_BUILD_MANIFEST:?Set HS_BUILD_MANIFEST to source/ELF hash metadata}"
: "${HS_SERVICE_RECEIPT:?Set HS_SERVICE_RECEIPT to a fresh private receipt directory}"
cd "$(dirname "$0")/.."
unset QNX_HOST_GUARD_ATTEMPT
exec python3 tools/r2_guarded_launch.py "$HS_SERVICE_RECEIPT" "$@"
