"""Generate the fixed mid-block cache replay sample from the original cluster 52 CSV."""
import csv
import hashlib
from pathlib import Path
import sys

path = Path(sys.argv[1])
if hashlib.sha256(path.read_bytes()).hexdigest() != 'cf4d37d041569bb30c3bc32b7b54dd40b40438c53ee72e4919acf810063d189a':
    raise ValueError('unexpected trace')
windows = [[] for _ in range(96)]
start = (31250 - 256) // 2
with path.open() as stream:
    records = csv.reader(stream)
    next(records)
    for position, (_, obj, _, _) in enumerate(records):
        block, offset = divmod(position, 31250)
        if start <= offset < start + 256:
            key = int(obj).to_bytes(8, 'little')
            for seed in range(3):
                digest = hashlib.blake2b(key, digest_size=8, key=bytes([seed])).digest()
                windows[32 * seed + block].append((digest[0] & 1) * 64 + (digest[1] & 63))
if position != 999999 or any(len(window) != 256 for window in windows):
    raise ValueError('incomplete trace')
print('static const unsigned char trace_requests[96][256] = {')
for window in windows:
    print('    {')
    for i in range(0, 256, 16):
        print('        ' + ', '.join(map(str, window[i:i + 16])) + ',')
    print('    },')
print('};')
