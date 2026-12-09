"""F2 transcript oracle and paced writes to an explicitly disposable export."""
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


# Different sizes guarantee a metadata delta even on coarse timestamp clocks.
CONFIGS = tuple((f"synthetic host revision {i}: " + "x" * i + "\n").encode()
                for i in range(6))


def run(call, app, guest, mountpoint, ownerlog, corpus, report, *, clock=None):
    import os
    from time import monotonic
    from boot_runtime import status
    clock = clock or monotonic
    path = corpus / "config.txt"
    log = guest + "/f2-client.log"
    arm = "HOSTSHARE F2 CONFIG_ARMED"
    expected = [f"HOSTSHARE F2 BASELINE crc={cksum(CONFIGS[0])} bytes={len(CONFIGS[0])}"]
    started = False
    target = f"{mountpoint}/config.txt"

    def checkpoint(n):
        deadline = clock() + 12
        for attempt in range(1, 13):
            if clock() >= deadline:
                break
            text = call(f"f2-observe-{n}-{attempt}", f"sleep 1; cat {log}; cat {ownerlog}", 5)
            marks = [line for line in text.splitlines() if line.startswith("HOSTSHARE F2 ") and line != arm]
            arms = text.splitlines().count(arm)
            if (marks != expected[:len(marks)] or arms > n or
                    "HOSTSHARE R2 FENCED" in text):
                raise ValueError("unexpected reload or arm transcript")
            if marks == expected and arms == n:
                return clock()
        raise ValueError("reload or next arm did not arrive")

    def require_arms(text, n):
        if text.splitlines().count(arm) != n or "HOSTSHARE R2 FENCED" in text:
            raise ValueError("watcher arm count changed unexpectedly")

    def reuse(label, n):
        nonlocal started
        started = True
        call(f"f2-{label}-launch",
             f"{app} --reload-config {target} > {log} 2>&1 & F2_PID=$!")
        baseline = f"HOSTSHARE F2 BASELINE crc={cksum(CONFIGS[-1])} bytes={len(CONFIGS[-1])}"
        text = call(f"f2-{label}-armed", f"sleep 2; cat {log}; cat {ownerlog}")
        require_arms(text, n)
        if [line for line in text.splitlines() if line.startswith("HOSTSHARE F2 ") and line != arm] != [baseline]:
            raise ValueError("replacement watcher did not start on the final fixture")
        text = call(f"f2-{label}-disconnect",
                    'kill -KILL "$F2_PID"; echo F2_KILL_RC=$?; wait "$F2_PID"; echo F2_WAIT_RC=$?', 10)
        started = False
        if status(text, "F2_KILL_RC") != 0 or status(text, "F2_WAIT_RC") not in (128 + 9, 256 + 9):
            raise ValueError("owned watcher disconnect not established")
        report[label] = True

    report.update(status="FAIL", edits=[])
    if path.read_bytes() != CONFIGS[0]:
        raise ValueError("F2 baseline changed before watcher launch")
    if call("f2-unarmed", f"cat {ownerlog}").splitlines().count(arm):
        raise ValueError("watcher armed before paced-edit phase")
    try:
        started = True
        call("f2-client", f"{app} --reload-config {target} > {log} 2>&1 & F2_PID=$!")
        armed_at = checkpoint(1)
        contender_log = guest + "/f2-contender.log"
        contender = call("f2-contender",
                         f"{app} --reload-config {target} > {contender_log} 2>&1; "
                         f'echo F2_CONTENDER_RC=$?; kill -0 "$F2_PID"; echo F2_PRIMARY_RC=$?; '
                         f"cat {contender_log}; cat {ownerlog}", 8)
        require_arms(contender, 1)
        if (status(contender, "F2_CONTENDER_RC") != 1 or status(contender, "F2_PRIMARY_RC") != 0 or
                [line for line in contender.splitlines() if line.startswith("HOSTSHARE F2 ") and line != arm] != expected):
            raise ValueError("independent contender was not refused after baseline and before arming")
        report["second_watcher_refused"] = True
        for i, data in enumerate(CONFIGS[1:], 1):
            if path.read_bytes() != CONFIGS[i-1]:
                raise ValueError("F2 fixture changed outside the runner")
            with path.open("r+b") as handle:
                handle.write(data)
                handle.truncate()
                handle.flush()
                os.fsync(handle.fileno())
            edited_at = clock()
            observed = path.read_bytes()
            if observed != data:
                raise ValueError("F2 host readback mismatch")
            crc = cksum(observed)
            expected.append(f"HOSTSHARE F2 RELOAD edit={i} crc={crc} bytes={len(data)}")
            entry = dict(edit=i, crc=crc, bytes=len(data), armed_before=armed_at, written=edited_at)
            report["edits"].append(entry)
            armed_at = checkpoint(i+1)
            entry["reload_and_next_arm_seen"] = armed_at
        # Keep the fixture unchanged for a full host-measured window even
        # if the guest's independent 30s select started before we saw its arm.
        text = call("f2-wait", f'sleep 30; wait "$F2_PID"; echo F2_WAIT_RC=$?; cat {log}; cat {ownerlog}', 40)
        started = False
        require_arms(text, 6)
        verify("\n".join(line for line in text.splitlines() if line != arm),
               CONFIGS, status(text, "F2_WAIT_RC"))
        elapsed = clock() - armed_at
        if elapsed < 30 or path.read_bytes() != CONFIGS[-1]:
            raise ValueError("quiet evidence too short or fixture changed")
        report.update(client_closed=True, seconds_since_final_arm=round(elapsed, 3), arms=6)
        reuse("reuse_after_close", 7)
        reuse("reuse_after_disconnect", 8)
        report["arms"] = 8
    finally:
        if started:
            try:
                # Only reference the job started by this shell, not a log PID.
                call("f2-abort", 'if [ -n "$F2_PID" ]; then kill -TERM "$F2_PID"; wait "$F2_PID"; fi', 10)
            except Exception as error:
                report["client_cleanup_error"] = type(error).__name__
