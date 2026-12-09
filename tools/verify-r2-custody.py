"""Read the attempt's terminal service and guard receipts; never acquire a lock."""
import argparse
from pathlib import Path
import re

from bounded_runner import read

STATE = Path('/home/ubuntu/qnx-host/lease-guard-v1')


def verify(receipt, state=STATE):
    binding = read(receipt / 'guard-attempt.json')
    token = binding['attempt']
    if not re.fullmatch(r'[0-9a-f]{32}', token):
        raise ValueError('invalid guard attempt token')
    verdict = read(state / (token + '.json'))
    service = read(receipt / 'reaped.json')
    claim = verdict['claim']
    if (claim['attempt'] != token or claim['state'] != 'unresolved' or claim['version'] != 1
            or verdict['verdict'] != 'reaped' or verdict['status'] != 0
            or service['unit'] != binding['unit'] or service['subtree_empty'] is not True
            or service['terminal'] != {'SERVICE_RESULT': 'success', 'EXIT_CODE': 'exited', 'EXIT_STATUS': '0'}):
        raise ValueError('guard and service do not prove successful teardown')
    unit = re.fullmatch(r'qnx-run-([0-9a-f]{32})\.service', binding['unit'])
    native = read(Path(binding['native_receipt']) / 'receipt.json')
    if (not unit or native['attempt_id'] != 'hostshare-r2-' + unit[1]
            or native['status'] != 'PASS_STABLE_WORKER' or native['stopped_reaped'] is not True):
        raise ValueError('no matching native R2 pass and owned QEMU reap')
    return token


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('service_receipt', type=Path)
    print('Verified successful R2 and guard reap:', verify(parser.parse_args().service_receipt))
