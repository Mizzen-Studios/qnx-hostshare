#!/bin/sh
# No qtest, PIRQ write, automatic fallback, installation or image build.
set -eu
: "${HS_ELF:?Set HS_ELF to the externally built QNX executable}"
: "${HS_IFS:?Set HS_IFS to the existing authorized IFS}"
: "${HS_DISK:?Set HS_DISK to the existing authorized data disk}"
: "${HS_BUILD_MANIFEST:?Set HS_BUILD_MANIFEST to source/ELF hash metadata}"
for f in "$HS_ELF" "$HS_IFS" "$HS_DISK" "$HS_BUILD_MANIFEST"; do test -r "$f" || { echo "Missing prerequisite: $f" >&2; exit 2; }; done
cd "$(dirname "$0")/.."
# Choose one absolute shared lock for ALL guest/SDK owners; never per-run locks.
HS_LOCK=${HS_LOCK:-/home/ubuntu/qnx-host/native-test.lock}
case "$HS_LOCK" in /*) ;; *) echo 'HS_LOCK must be absolute' >&2; exit 2;; esac
export HS_LOCK
# The unit, not this shell, owns the complete runner and its exclusive lease.
: "${HS_SERVICE_RECEIPT:?Set HS_SERVICE_RECEIPT to a fresh private receipt directory}"
custody=
for arg do
    if [ "$arg" = --stable-worker ]; then custody=--custody; break; fi
done
exec python3 tools/bounded_runner.py launch "$HS_SERVICE_RECEIPT" --seconds 1800 --forward-prefix HS_ ${custody:+"$custody"} -- python3 tools/run-native-suite.py "$@"
