"""Recheck the saved request and reply bytes with the benchmark's host validator."""
import csv
import ctypes as c
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'lwip'))
from relay import load

lib = load(sys.argv[1])
with open(sys.argv[2]) as f:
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
print('Verified four 64-byte UDP echoes across both transports.')
