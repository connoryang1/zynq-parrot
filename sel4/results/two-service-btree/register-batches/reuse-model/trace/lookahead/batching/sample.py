"""Generate the fixed mid-block cache replay sample from the original cluster 52 CSV."""
import argparse
import csv
import hashlib
from itertools import groupby
from pathlib import Path
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('path', type=Path)
parser.add_argument('--coverage', action='store_true',
                    help='count route opportunities on consecutive 256-request windows over the full file')
args = parser.parse_args()
path = args.path
if hashlib.sha256(path.read_bytes()).hexdigest() != 'cf4d37d041569bb30c3bc32b7b54dd40b40438c53ee72e4919acf810063d189a':
    raise ValueError('unexpected trace')
windows = [[] for _ in range(96)]
start = (31250 - 256) // 2
placements = [bytearray() for _ in range(3)]
with path.open() as stream:
    records = csv.reader(stream)
    next(records)
    for position, (_, obj, _, _) in enumerate(records):
        block, offset = divmod(position, 31250)
        if args.coverage or start <= offset < start + 256:
            key = int(obj).to_bytes(8, 'little')
            for seed in range(3):
                digest = hashlib.blake2b(key, digest_size=8, key=bytes([seed])).digest()
                worker = digest[0] & 1
                if args.coverage:
                    placements[seed].append(worker)
                if start <= offset < start + 256:
                    windows[32 * seed + block].append(worker * 64 + (digest[1] & 63))
if position != 999999 or any(len(window) != 256 for window in windows):
    raise ValueError('incomplete trace')
if args.coverage:
    out = csv.writer(sys.stdout, lineterminator='\n')
    out.writerow(('placement','width','keys','calls','bindings','protected_calls','protected_keys'))
    for seed, destinations in enumerate(placements):
        for width in (1, 4):
            calls = bindings = protected_calls = protected_keys = 0
            for pos in range(0, len(destinations), 256):
                for _, group in groupby(destinations[pos:pos + 256]):
                    keys = len(list(group))
                    count = (keys + width - 1) // width
                    calls += count
                    if count >= 8:
                        bindings += 1
                        protected_calls += count
                        protected_keys += keys
            out.writerow((seed, width, len(destinations), calls, bindings, protected_calls, protected_keys))
    sys.exit(0)
print('static const unsigned char trace_requests[96][256] = {')
for window in windows:
    print('    {')
    for i in range(0, 256, 16):
        print('        ' + ', '.join(map(str, window[i:i + 16])) + ',')
    print('    },')
print('};')
