"""Offline F2 transcript oracle. Does not write the export or launch a guest."""
from stable_worker_acceptance import cksum


def verify(text, configs, exit_code):
    """Require baseline + five unique paced fixture revisions + quiet marker.

    Caller must preserve the host edit sequence/timing and wait for each arm.
    A transcript alone cannot prove edits really occurred or wall-clock silence.
    """
    if len(configs) != 6 or len(set(configs)) != 6 or exit_code != 0:
        raise ValueError("six distinct fixtures and clean sample exit required")
    expected = [f"HOSTSHARE F2 BASELINE crc={cksum(configs[0])} bytes={len(configs[0])}"]
    expected.extend(f"HOSTSHARE F2 RELOAD edit={i} crc={cksum(data)} bytes={len(data)}"
                    for i, data in enumerate(configs[1:], 1))
    expected.append("HOSTSHARE F2 QUIET seconds=30")
    if [line for line in text.splitlines() if line.startswith("HOSTSHARE F2 ")] != expected:
        raise ValueError("missing, extra, disordered or mismatched F2 records")
    return True
