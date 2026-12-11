"""Emit the first three trace windows triggered by the preceding 256 requests."""
import csv
import hashlib
from pathlib import Path
import sys

source = Path(sys.argv[1])
if hashlib.sha256(source.read_bytes()).hexdigest() != "cf4d37d041569bb30c3bc32b7b54dd40b40438c53ee72e4919acf810063d189a":
    raise ValueError("expected pinned Twitter cluster 52 sample")
requests = bytearray()
with source.open() as stream:
    rows = csv.reader(stream)
    next(rows)
    for _, obj, _, _ in rows:
        digest = hashlib.blake2b(int(obj).to_bytes(8, "little"), digest_size=8, key=b"\x00").digest()
        requests.append((digest[0] & 1) * 64 + (digest[1] & 63))
windows = []
for start in range(500000, len(requests) - 255, 256):
    ones = sum(key >= 64 for key in requests[start-256:start])
    if max(ones, 256 - ones) >= 169:
        print(f"start={start} previous_worker={int(ones > 128)} previous_count={max(ones, 256-ones)}",
              file=sys.stderr)
        windows.append(requests[start:start+256])
        if len(windows) == 3:
            break
if len(windows) != 3:
    raise ValueError("expected three triggered windows")
print("static const unsigned char trace_requests[3][256] = {")
for window in windows:
    print("    {")
    for offset in range(0, 256, 16):
        print("        " + ", ".join(map(str, window[offset:offset+16])) + ",")
    print("    },")
print("};")
