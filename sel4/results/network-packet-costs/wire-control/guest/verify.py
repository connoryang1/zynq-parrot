"""Recheck the saved request and reply bytes with the benchmark's host validator."""
import argparse
import csv
import ctypes as c
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'lwip'))
from relay import load

args = argparse.ArgumentParser(description=__doc__)
args.add_argument('library')
args.add_argument('client_record', type=Path)
args.add_argument('--guest', type=Path, help='matching guest transcript extract from the live run')
params = args.parse_args()
lib = load(params.library)
with params.client_record.open() as f:
    rows = list(csv.DictReader(f, delimiter='\t'))
routes = ['ipc', 'protected', 'protected', 'ipc']
if [r['route'] for r in rows] != routes:
    raise ValueError('route order mismatch')
last = None
for i, row in enumerate(rows):
    request = bytes.fromhex(row['request_ipv4_hex'])
    reply = bytes.fromhex(row['reply_ipv4_hex'])
    ident = c.c_uint16()
    if 'request_sequence' in row:
        expected = c.create_string_buffer(92)
        length = c.c_size_t()
        if (lib.bp_lwip_udp_build_request(expected, len(expected), 64,
                                          int(row['request_sequence']), c.byref(length)) or
                expected.raw[:length.value] != request):
            raise ValueError('request sequence mismatch')
    if (int(row['slot']) != i or len(request) != 92 or len(reply) != 92 or
        lib.bp_lwip_udp_verify_reply(request, len(request), reply, len(reply), c.byref(ident)) or
        (last is not None and ident.value != (last + 1) % 65536)):
        raise ValueError('invalid IPv4 reply in slot %d' % i)
    if 'reply_id' in row and ident.value != int(row['reply_id']):
        raise ValueError('reply identifier mismatch')
    last = ident.value
if params.guest:
    lines = iter(params.guest.read_text().splitlines())
    expected = []
    for i, row in enumerate(rows):
        mode = 'ipc' if row['route'] == 'ipc' else 'fixed'
        expected.extend([
            re.escape(f'WIRE_READY {i} 0'),
            re.escape(f'WIRE_REPLY {i} 0 ' + row['reply_ipv4_hex']),
            rf'SEL4_NETWORK_RAW payload=64 slot={i} mode={mode} calls=1 bind_cycles=\d+ unbind_cycles=\d+ samples=(?:\d+:){{5}}\d+',
        ])
    expected.extend([
        r'SEL4_NETWORK_COMPLETE stack=lwip-2\.2\.1 protocol=ipv4-udp-echo interface=console payloads=64 operations=4 checksums=verified payload=verified sequence=verified first=retained lifecycle=separate setup_cycles=\d+',
        r'SEL4_NETWORK_CLEANUP cycles=\d+ process=destroyed',
        re.escape('Test suite passed. 3 tests passed. 0 tests disabled.'),
        re.escape('halting...INFO:    CORE PASS'),
        re.escape('INFO:    BSG PASS'),
    ])
    for pattern in expected:
        if not re.fullmatch(pattern, next(lines, '')):
            raise ValueError('guest route, packet or verdict differs from expected record')
    if next(lines, None) is not None:
        raise ValueError('unexpected trailing guest records')
print('Verified four 64-byte UDP echoes across both transports.')
