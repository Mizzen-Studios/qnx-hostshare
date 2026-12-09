"""Guest acceptance steps for an already admitted boot; no launcher or lease."""
import re
import shlex
import subprocess
from hashlib import sha256
from time import monotonic

from boot_runtime import status
from handoff_oracle import verify as verify_conformance
from split_r1 import frontend_pid, stop_command, verify_stop

SCOPE = "between-request RPC worker replacement, with the PCI/IRQ/DMA owner kept alive"
EXCLUDES = ("transport-owner death", "mid-request replay", "IRQ/MSI-X release after owner death")
BOUNDARY, TOTAL = 524293, 1048576


def record(text, prefix, pattern):
    lines = [line for line in text.splitlines() if line.startswith(prefix)]
    if len(lines) != 1 or not (match := re.fullmatch(re.escape(prefix) + pattern, lines[0])):
        raise ValueError("missing, duplicate or malformed marker: " + prefix)
    return tuple(map(int, match.groups()))


def replacement(text, owner, factory, worker):
    if 'HOSTSHARE R2 FENCED' in text:
        raise ValueError("worker link fenced")
    prefix = f"HOSTSHARE R2 scope={SCOPE} owner="
    initial, = [line for line in text.splitlines() if line.startswith(prefix) and " old=" not in line]
    if initial != f"{prefix}{owner} worker={worker} epoch=1 factory={factory}":
        raise ValueError("initial custody changed")
    fields = record(text, f"{prefix}{owner} old=",
                    r"(\d+) worker=(\d+) epoch=(\d+) generation=(\d+) serial=(\d+)"
                    r" factory=(\d+) reaped=(\d+) signal=(\d+) submitted=(\d+)"
                    r" avail=(\d+) used=(\d+) consumed=(\d+)")
    old, new, epoch, generation, serial, parent, reaped, sig, *rings = fields
    if (old != worker or reaped != old or parent != factory or sig != 9 or
            new <= 1 or new in (old, owner, factory) or (epoch, generation) != (2, 1) or
            serial <= 0 or len(set(rings)) != 1 or not 0 <= rings[0] <= 65535):
        raise ValueError("replacement custody, generation or idle-ring mismatch")
    return new, serial, rings[0]


def parked(text, prefix_crc):
    pid, fd, offset, crc = record(text, "HOSTSHARE SAME_FD PARK ",
                                  r"pid=(\d+) fd=(\d+) offset=(\d+) crc=(\d+)")
    if pid <= 1 or fd < 3 or (offset, crc) != (BOUNDARY, prefix_crc):
        raise ValueError("bad same-FD prefix")
    if "HOSTSHARE SAME_FD DONE " in text:
        raise ValueError("reader was not parked")
    return pid, fd


def completed(text, identity, prefix_crc, total_crc):
    done, = [line for line in text.splitlines() if line.startswith("HOSTSHARE SAME_FD DONE ")]
    if parked("\n".join(line for line in text.splitlines() if line != done), prefix_crc) != identity:
        raise ValueError("park identity changed")
    pid, fd, start, offset, crc = record(text, "HOSTSHARE SAME_FD DONE ",
                                         r"pid=(\d+) fd=(\d+) start=(\d+) offset=(\d+) crc=(\d+)")
    if (pid, fd) != identity or (start, offset, crc) != (BOUNDARY, TOTAL, total_crc):
        raise ValueError("same-FD suffix/offset/checksum mismatch")


def cksum(data):
    crc, size = map(int, subprocess.check_output(["cksum"], input=data).split())
    if size != len(data):
        raise ValueError("bad host checksum length")
    return crc


def run(command, save, app, guest, mountpoint, tag, corpus, report, *, f2=False, begin_cleanup=lambda: None):
    """Use existing bounded serial command/save callbacks after separate admission.

    Requires a fresh private guest scratch directory and the usual handoff corpus.
    No other mount clients or external signals during the parked interval.
    """
    if not all(re.fullmatch(r"/[a-zA-Z0-9_./-]+", path) and
               all(p not in ('', '.', '..') for p in path[1:].split('/'))
               for path in (app, guest, mountpoint)) or not re.fullmatch(r"[\w.-]+", tag, re.ASCII):
        raise ValueError("unsafe guest argument")
    report.update(scope=SCOPE, excludes=list(EXCLUDES), normal_stop={"passed": False})
    data = (corpus / "1MiB").read_bytes()
    if len(data) != TOTAL:
        raise ValueError("missing 1 MiB corpus")
    prefix_crc, full_crc = cksum(data[:BOUNDARY]), cksum(data)
    before = {p.relative_to(corpus): sha256(p.read_bytes()).digest()
              for p in corpus.rglob("*") if p.is_file()}
    ownerlog, readerlog, grant = (shlex.quote(f"{guest}/{name}")
                                  for name in ("r2-owner.log", "r2-reader.log", "r2-grant"))

    def call(name, script, timeout=15):
        marker = "R2_" + name.upper().replace("-", "_") + "_END"
        return save(name, command(script + f"; echo {marker}", marker, timeout))

    def observe(name, log, snippet, seconds):
        deadline = monotonic() + seconds
        attempt = 0
        while monotonic() < deadline:
            attempt += 1
            text = call(f"{name}-{attempt}", f"sleep 1; cat {log}", min(10, max(0.001, deadline - monotonic())))
            if snippet in text or "HOSTSHARE R2 FENCED" in text:
                return text
        raise ValueError(f"timed out waiting for {snippet}")

    if status(call("r2-scratch", f"(umask 077; mkdir {guest}); echo R2_SCRATCH_RC=$?"),
              "R2_SCRATCH_RC") != 0:
        raise ValueError("private scratch directory already exists or cannot be created")
    launch = call("r2-start", f"{app} --tag {tag} --mountpoint {mountpoint} --pci-line "
                  f"--mount-stable-worker {'--watch-config ' if f2 else ''}> {ownerlog} 2>&1 & HS_PID=$!; echo R2_OWNER=$HS_PID")
    owner = status(launch, "R2_OWNER")
    start = observe("r2-ready", ownerlog, "HOSTSHARE MOUNT READY ", 35)
    front = frontend_pid(start, owner, mountpoint)
    reader = None
    cleanup_worker = None
    try:
        worker, factory = record(start, f"HOSTSHARE R2 scope={SCOPE} owner={owner} ",
                                 r"worker=(\d+) epoch=1 factory=(\d+)")
        if min(front, owner, factory, worker) <= 1 or len({front, owner, factory, worker}) != 4:
            raise ValueError("invalid initial custody")
        cleanup_worker = worker
        launch = call("r2-reader", f"{app} --same-fd {mountpoint}/1MiB {grant} > {readerlog} 2>&1 & "
                      "R2_READER_PID=$!; echo R2_READER=$R2_READER_PID")
        child = status(launch, "R2_READER")
        if not 1 < child < 10**9 or child in (front, owner, factory, worker):
            raise ValueError("invalid launched reader PID")
        reader = child
        identity = parked(observe("r2-park", readerlog, "HOSTSHARE SAME_FD PARK ", 120), prefix_crc)
        if identity[0] != child:
            raise ValueError("reader is not the launched client")
        signalled = call("r2-rotate", 'kill -USR1 "$HS_PID"; echo R2_SIGNAL_RC=$?')
        if status(signalled, "R2_SIGNAL_RC") != 0:
            raise ValueError("rotation request failed")
        text = observe("r2-proof", ownerlog, f"owner={owner} old=", 10)
        new, serial, ring = replacement(text, owner, factory, worker)
        if new in (front, identity[0]):
            raise ValueError("replacement aliases a live peer")
        cleanup_worker = new
        released = call("r2-release", f"(set -C; : > {grant}); echo R2_GRANT_RC=$?")
        if status(released, "R2_GRANT_RC") != 0:
            raise ValueError("grant creation failed")
        done = call("r2-same-fd", f'wait "$R2_READER_PID"; echo R2_READ_RC=$?; cat {readerlog}', 240)
        reader = None  # The shell has already waited for its job.
        if status(done, "R2_READ_RC") != 0:
            raise ValueError("same-FD reader failed")
        completed(done, identity, prefix_crc, full_crc)
        report["replacement"] = dict(owner=owner, frontend=front, factory=factory, old=worker, worker=new,
                                     epoch=2, serial=serial, ring=ring)
        report["same_fd"] = dict(pid=identity[0], fd=identity[1], boundary=BOUNDARY, bytes=TOTAL,
                                 prefix_crc=prefix_crc, crc=full_crc, fixture_sha256=sha256(data).hexdigest())
        path = f"{mountpoint}/1MiB"
        text = call("r2-checksum", f"{app} --checksum {path}; echo CHECK_RC=$?", 240)
        checksum_lines = [line for line in text.splitlines() if line.startswith("HOSTSHARE CHECKSUM ")]
        if status(text, "CHECK_RC") != 0 or checksum_lines != [f"HOSTSHARE CHECKSUM {full_crc} {TOTAL} {path}"]:
            raise ValueError("independent full-file checksum mismatch")
        report["checksum_1MiB"] = dict(passed=True, posix_cksum=full_crc, bytes=TOTAL,
                                       fixture_sha256=sha256(data).hexdigest())
        text = call("r2-conformance", f"{app} --conformance {mountpoint}; echo CONFORMANCE_RC=$?", 240)
        report["conformance"] = verify_conformance(text, corpus)
        if (status(text, "CONFORMANCE_RC") != 0 or before !=
                {p.relative_to(corpus): sha256(p.read_bytes()).digest()
                 for p in corpus.rglob("*") if p.is_file()}):
            raise ValueError("conformance failed or host corpus changed")
        report["conformance"].update(passed=True, host_corpus_unchanged=True)
        if f2:
            from config_reload_acceptance import run as run_f2
            run_f2(call, app, guest, mountpoint, ownerlog, corpus, report["f2"])
    finally:
        begin_cleanup()
        if reader is not None:
            try:
                call("r2-reader-abort", f'kill -TERM {reader}; wait "$R2_READER_PID"', 10)
            except Exception as error:
                report["reader_cleanup_error"] = type(error).__name__
        try:
            report["normal_stop"]["attempted"] = True
            text = save("r2-term", command(stop_command(front, owner, mountpoint, ownerlog),
                                          "SPLIT_STOP_DONE", 30))
            if "replacement" in report and replacement(text, owner, factory, worker) != (new, serial, ring):
                raise ValueError("replacement evidence changed before TERM")
            if cleanup_worker is not None:
                report["normal_stop"]["passed"] = verify_cleanup(text, factory, cleanup_worker)
        except Exception as error:
            report["normal_stop"]["error"] = type(error).__name__
    if not report["normal_stop"]["passed"]:
        raise ValueError("stable-worker normal TERM cleanup was not proved")
    if f2:
        if text.splitlines().count("HOSTSHARE F2 CONFIG_ARMED") != 8:
            raise ValueError("final owner log does not confirm exactly eight arms")
        report["f2"]["status"] = "PASS"


def verify_cleanup(text, factory, worker):
    lines = text.splitlines()
    marks = ["HOSTSHARE MOUNT TERM_DETACHED", f"HOSTSHARE R2 WORKERS_REAPED factory={factory} worker={worker}",
             "HOSTSHARE SPLIT_RESET status=0 queue_enable=0", "HOSTSHARE SPLIT_PCI bus_master=0",
             "HOSTSHARE SPLIT_IRQ detached", "HOSTSHARE R2 DMA_UNMAPPED", "HOSTSHARE R2 PCI_DETACHED"]
    return (verify_stop(text) and "HOSTSHARE R2 FENCED" not in text and
            all(lines.count(line) == 1 for line in marks) and
            [lines.index(line) for line in marks] == sorted(lines.index(line) for line in marks))
