"""Check the December stock receipt against public fixtures; never runs a VM."""
import hashlib
import json
import math
from pathlib import Path
import sys

from config_reload_acceptance import CONFIGS
from stable_worker_acceptance import BOUNDARY, TOTAL, cksum


def require(ok, message):
    if not ok:
        raise ValueError(message)


def check(r):
    f = r["f2"]
    require(r["status"] == "PASS_F2_CONFIG_NOTIFY" and f["status"] == "PASS",
            "missing pass verdict")
    require(len(f["edits"]) == 5 and f["arms"] == 8, "wrong edit or arm count")
    end = -1
    for n, (edit, data) in enumerate(zip(f["edits"], CONFIGS[1:]), 1):
        require((edit["edit"], edit["bytes"], edit["crc"]) ==
                (n, len(data), cksum(data)), f"edit {n}: fixture mismatch")
        a, b, c = (edit[k] for k in ("armed_before", "written", "reload_and_next_arm_seen"))
        require(all(math.isfinite(t) for t in (a,b,c)) and
                (a == end if n > 1 else a >= 0) and a <= b < c, f"edit {n}: order")
        end = c
    quiet = f["seconds_since_final_arm"]
    require(math.isfinite(quiet) and quiet >= 30, "quiet window too short")
    require(all(f[k] is True for k in ("second_watcher_refused", "client_closed",
                                      "reuse_after_close", "reuse_after_disconnect")), "missing watcher checks")
    data = bytes(range(256)) * 4096
    same, full = r["same_fd"], r["checksum_1MiB"]
    digest = hashlib.sha256(data).hexdigest()
    crc = cksum(data)
    require((same["boundary"], same["bytes"], same["prefix_crc"], same["crc"],
             same["fixture_sha256"]) == (BOUNDARY, TOTAL, cksum(data[:BOUNDARY]), crc, digest),
            "same-descriptor fixture mismatch")
    require(same["pid"] > 1 and same["fd"] >= 3 and
            (full["bytes"], full["posix_cksum"], full["fixture_sha256"]) == (TOTAL, crc, digest)
            and full["passed"] is True and r["conformance"] is True, "missing R2 checks")


if __name__ == "__main__":
    try:
        check(json.loads(Path(sys.argv[1]).read_text()))
    except (IndexError, OSError, ValueError, KeyError, TypeError) as exc:
        sys.exit(f"Receipt consistency FAIL: {exc}")
    print("Receipt consistency PASS — not authentication or a native rerun")
