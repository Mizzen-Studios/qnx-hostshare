"""Strict transcript gates for R1; this module does not launch anything."""
import re
from boot_runtime import status

def frontend_pid(text, backend, mountpoint):
    lines = text.replace('\r', '').splitlines()
    marks = [x for x in lines if x.startswith('HOSTSHARE SPLIT_FRONTEND pid=')]
    if len(marks) != 1:
        raise ValueError('missing or duplicate frontend PID marker')
    match = re.fullmatch(r'HOSTSHARE SPLIT_FRONTEND pid=([1-9]\d{0,8}) backend=([1-9]\d{0,8}) generation=1', marks[0])
    if not match:
        raise ValueError('invalid PID marker')
    front, observed = map(int, match.groups())
    required = (
        'HOSTSHARE SPLIT_DMA matching_contiguous_extent=16384',
        'HOSTSHARE SPLIT_FRONTEND ABILITIES IO,MEM_PHYS,PATHSPACE,INTERRUPT denied',
        f'HOSTSHARE MOUNT READY {mountpoint} READONLY',
    )
    if min(front, backend) <= 1 or front == backend or observed != backend or any(lines.count(x) != 1 for x in required):
        raise ValueError('split identity, DMA, or mount gate failed')
    privilege = r'HOSTSHARE PRIVILEGE uid=65534 euid=65534 gid=65534 IO_REACQUIRE_RC=-1 errno=[1-9]\d* ROOT_REACQUIRE_RC=-1 errno=[1-9]\d*'
    if sum(bool(re.fullmatch(privilege, line)) for line in lines) != 1:
        raise ValueError('frontend privilege verification missing')
    return front

def stop_command(front, backend, mountpoint, log):
    if not (1 < front < 10**9 and 1 < backend < 10**9 and front != backend):
        raise ValueError('unsafe stop PIDs')
    return (f'kill -TERM {front}; echo TERM_RC=$?; wait "$HS_PID"; echo BACKEND_WAIT_RC=$?; '
            f'kill -0 {front}; echo FRONT_ALIVE_RC=$?; kill -0 {backend}; echo BACK_ALIVE_RC=$?; '
            f'[ ! -e {mountpoint} ] && [ ! -e {mountpoint}/hello.txt ]; echo PATH_ABSENT_RC=$?; '
            f'cat {log}; echo SPLIT_STOP_DONE')

def verify_stop(text):
    lines = text.replace('\r', '').splitlines()
    return (all(status(text, key) == 0 for key in ('TERM_RC', 'BACKEND_WAIT_RC', 'PATH_ABSENT_RC')) and
            all(status(text, key) != 0 for key in ('FRONT_ALIVE_RC', 'BACK_ALIVE_RC')) and
            all(lines.count(line) == 1 for line in (
              'HOSTSHARE MOUNT TERM_DETACHED',
              'HOSTSHARE SPLIT_RESET status=0 queue_enable=0',
              'HOSTSHARE SPLIT_PCI bus_master=0',
              'HOSTSHARE SPLIT_IRQ detached')))
