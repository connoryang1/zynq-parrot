"""Encode the pinned USGS JSON and a per-record independent oracle."""
import hashlib
import json
from pathlib import Path
import sys

data = Path(sys.argv[1]).read_bytes()
if hashlib.sha256(data).hexdigest() != "fdb0b8557b2dc30712b65c296ebf55c3793ab2c54f1f8f8d62c252a0e63c1a68":
    raise ValueError("unexpected catalog")
lines = data.splitlines()
if len(lines) != 64 or max(map(len, lines)) > 1016:
    raise ValueError("catalog does not fit the benchmark")
print("static const struct { char json[1016]; unsigned length, expected; }"
      " catalog[64] __attribute__((aligned(4096))) = {")
for line in reversed(lines):  # assembly loop counts down, so replay in file order
    expected = json.loads(line)["properties"]["sig"]
    print("{" + json.dumps(line.decode("ascii")) + f", {len(line)}, {expected}" + "},")
print("};")
print('_Static_assert(sizeof(catalog) == 65536, "catalog stride");')
