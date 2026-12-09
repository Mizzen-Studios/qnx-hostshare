"""Portable serial staging: bounded lines, acknowledgments, actual byte readback."""
import hashlib
import re
import time
import uuid
from recording_transport import match_lines

CHUNK_BYTES = 192
LINE_BYTES = 896  # Includes LF. Runtime probe required; not a QNX limit claim.
MAX_PAYLOAD_BYTES = 256 * 1024
ACK = re.compile(rb'RT_[a-f0-9]{32}_\d+_\d+')


def parse_readback(raw, begin, end):
    lines = match_lines(raw)
    if lines.count(begin) != 1 or lines.count(end) != 1:
        raise ValueError('readback framing')
    a, b = lines.index(begin), lines.index(end)
    if a >= b:
        raise ValueError('readback marker order')
    fields = lines[a+1:b]
    if any(not re.fullmatch(rb'(?:[ \t]*[a-f0-9]{2})*[ \t]*', line) for line in fields):
        raise ValueError('readback nonhex')
    return bytes.fromhex(b' '.join(fields).decode('ascii'))


def transfer(payload, destination, exchange, log, *, readback, chunk_bytes=CHUNK_BYTES,
             timeout=20, budget=900, clock=time.monotonic):
    """Exchange takes (wire, expected standalone ACK, seconds); never retry a write.

    Readback takes (destination, seconds) and must return actual unmodified file
    bytes, not ACK-derived data. Neither callback may persist raw payload logs.
    """
    if not re.fullmatch(r'/(?:tmp|data/hostshare|data/hs-[0-9a-f]{32}|boot)/[A-Za-z0-9_-]{1,24}', destination):
        raise ValueError('destination')
    if (not 1 <= chunk_bytes <= CHUNK_BYTES or not 0 < timeout <= 30 or
            not 0 < budget <= 900 or len(payload) > MAX_PAYLOAD_BYTES):
        raise ValueError('bounds')
    nonce = uuid.uuid4().hex
    deadline = clock() + budget
    seq = offset = maximum = 0

    def ack_tail(sequence, end_offset):
        return f" && printf '\\nRT_%s_%s_%s\\n' '{nonce}' '{sequence}' '{end_offset}'\n"

    # Account for the real path and the widest possible counters before any
    # write. Even one-byte chunks cannot advance seq past len(payload)+1.
    append = "' >> " + destination
    available = LINE_BYTES - len("printf '" + append + ack_tail(len(payload) + 1, len(payload)))
    chunk_bytes = min(chunk_bytes, available // 4)
    if chunk_bytes < 1:
        raise ValueError('no data fits command bound')

    def request(body, end_offset, phase, pad=False):
        nonlocal seq, offset, maximum
        marker = ('RT_%s_%d_%d' % (nonce, seq, end_offset)).encode()
        tail = ack_tail(seq, end_offset)
        if pad:
            # Non-mutating, late check on the received argument and exact boundary.
            # Use the same TTY, pacing and shell as payload commands.
            left, right = "(set -- '", "'; [ \"${#1}\" -eq %04d ])"
            length = LINE_BYTES - len(left + (right % 0) + tail)
            body = left + 'x' * length + right % length
        wire = (body + tail).encode('ascii')
        if len(wire) > LINE_BYTES or wire.count(b'\n') != 1:
            raise ValueError('command bound')
        maximum = max(maximum, len(wire))
        remaining = deadline - clock()
        if remaining <= 0:
            raise TimeoutError('global transfer deadline')
        log({'event': 'send', 'phase': phase, 'seq': seq, 'offset': end_offset,
             'wire_bytes': len(wire), 'mono': clock()})
        reply = exchange(wire, marker, min(timeout, remaining))
        acks = [line for line in match_lines(reply) if ACK.fullmatch(line)]
        if acks != [marker]:
            raise ValueError('missing/duplicate/stale ack')
        if clock() >= deadline:
            raise TimeoutError('global transfer deadline')
        log({'event': 'ack', 'phase': phase, 'seq': seq, 'offset': end_offset, 'mono': clock()})
        offset = end_offset
        seq += 1

    try:
        request('', 0, 'line-probe', pad=True)
        request(': > ' + destination, 0, 'init')
        for i in range(0, len(payload), chunk_bytes):
            block = payload[i:i+chunk_bytes]
            octal = ''.join('\\%03o' % b for b in block)
            request("printf '" + octal + append, i + len(block), 'data')
        remaining = min(120, deadline - clock())
        if remaining <= 0:
            raise TimeoutError('readback budget')
        observed = readback(destination, remaining)
        if observed != payload:
            raise ValueError('actual guest byte readback mismatch')
        if clock() >= deadline:
            raise TimeoutError('global transfer deadline')
        result = {'bytes': len(observed), 'sha256': hashlib.sha256(observed).hexdigest(),
                  'acks': seq, 'max_command_bytes': maximum,
                  'integrity_method': 'guest-od-exact-byte-compare-host-sha256',
                  'guest_hash_applet_used': False, 'verified_before_execution': True,
                  'nonce': nonce, 'chunk_bytes': chunk_bytes, 'budget_seconds': budget}
        log({'event': 'terminal', 'status': 'VERIFIED', 'result': result, 'mono': clock()})
        return result
    except BaseException as error:
        log({'event': 'terminal', 'status': 'FAILED', 'seq': seq, 'offset': offset,
             'error_type': type(error).__name__, 'mono': clock()})
        raise
