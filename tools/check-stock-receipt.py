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


def finite_number(value):
    try:
        return type(value) in (int, float) and math.isfinite(value)
    except OverflowError:
        return False


def load_receipt(path):
    def unique_fields(pairs):
        result = {}
        for key, value in pairs:
            require(key not in result, f"duplicate receipt field: {key}")
            result[key] = value
        return result

    return json.loads(Path(path).read_text(), object_pairs_hook=unique_fields)


def check_recording(r, stock):
    """Check the public recording projection against fixtures and stock pins."""
    require(r["result"] == "PASS_F2_CONFIG_NOTIFY" and type(r["target_boots"]) is int and r["target_boots"] == 1
            and r["checksum_algorithm"] == "POSIX cksum", "wrong recording scope")
    for key, stock_key in (("ifs_sha256", "image_sha256"), ("disk_sha256", "disk_sha256"),
                           ("elf_sha256", "elf_sha256")):
        require(r[key] == stock[stock_key], f"recording pin mismatch: {key}")
    require(isinstance(r.get("baseline"), dict), "baseline must be an object")
    require(isinstance(r.get("edits"), list) and all(isinstance(row, dict) for row in r["edits"]),
            "edits must be an array of objects")
    require(all(type(r["baseline"].get(k)) is int for k in ("crc", "bytes")) and r["baseline"] == {"crc": cksum(CONFIGS[0]), "bytes": len(CONFIGS[0])},
            "baseline fixture mismatch")
    require(all(type(row.get(k)) is int for row in r["edits"] for k in ("edit", "crc", "bytes"))
            and r["edits"] == [{"edit": i, "crc": cksum(data), "bytes": len(data)}
                            for i, data in enumerate(CONFIGS[1:], 1)], "edit fixture/order mismatch")
    quiet = r["quiet_seconds_after_final_arm"]
    require(finite_number(quiet) and quiet >= 30, "quiet window too short")
    require(type(r["qemu_exit_rc"]) is int and r["qemu_exit_rc"] == 0 and all(r[key] is True for key in (
        "second_watcher_refused", "reuse_after_close", "reuse_after_disconnect",
        "stopped_reaped", "service_subtree_empty")), "missing watcher or teardown evidence")


def check(r):
    f = r["f2"]
    require(r["status"] == "PASS_F2_CONFIG_NOTIFY" and f["status"] == "PASS",
            "missing pass verdict")
    require(type(f["arms"]) is int, "arm count must be an integer")
    require(len(f["edits"]) == 5 and f["arms"] == 8, "wrong edit or arm count")
    end = -1
    for n, (edit, data) in enumerate(zip(f["edits"], CONFIGS[1:]), 1):
        require(all(type(edit[k]) is int for k in ("edit", "bytes", "crc")),
                f"edit {n}: expected integer fields")
        require((edit["edit"], edit["bytes"], edit["crc"]) ==
                (n, len(data), cksum(data)), f"edit {n}: fixture mismatch")
        a, b, c = (edit[k] for k in ("armed_before", "written", "reload_and_next_arm_seen"))
        require(all(finite_number(t) for t in (a,b,c)) and
                (a == end if n > 1 else a >= 0) and a <= b < c, f"edit {n}: order")
        end = c
    quiet = f["seconds_since_final_arm"]
    require(finite_number(quiet) and quiet >= 30, "quiet window too short")
    require(all(f[k] is True for k in ("second_watcher_refused", "client_closed",
                                      "reuse_after_close", "reuse_after_disconnect")), "missing watcher checks")
    data = bytes(range(256)) * 4096
    same, full = r["same_fd"], r["checksum_1MiB"]
    require(all(type(same[k]) is int for k in ("boundary", "bytes", "prefix_crc", "crc", "pid", "fd"))
            and all(type(full[k]) is int for k in ("bytes", "posix_cksum")),
            "R2 count and checksum fields must be integers")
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
        receipt = load_receipt(sys.argv[1])
        if len(sys.argv) == 3:
            check_recording(receipt, load_receipt(sys.argv[2]))
        elif len(sys.argv) == 2:
            check(receipt)
        else:
            raise ValueError("usage: check-stock-receipt.py RECEIPT [STOCK_REFERENCE]")
    except (IndexError, OSError, ValueError, KeyError, TypeError) as exc:
        sys.exit(f"Receipt consistency FAIL: {exc}")
    print("Receipt consistency PASS — not authentication or a native rerun")
