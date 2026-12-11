"""Map ordered object IDs to two workers and emit three fixed FPGA replay windows."""
import argparse
import csv
import hashlib
from pathlib import Path
import sys

parser = argparse.ArgumentParser()
parser.add_argument("trace", type=Path)
parser.add_argument("--header", type=Path)
args = parser.parse_args()
expected = "cf4d37d041569bb30c3bc32b7b54dd40b40438c53ee72e4919acf810063d189a"
if hashlib.sha256(args.trace.read_bytes()).hexdigest() != expected:
    raise ValueError("expected pinned libCacheSim cluster52 CSV sample")
windows = [[], [], []]
starts = [0, 500000, 1000000 - 256]
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("seed", "requests", "worker0", "visits", "visits_at_least_8",
              "requests_in_long_visits", "requests_from_eighth_on", "longest_visit"))
for seed in range(3):
    worker0 = visits = long_visits = long_requests = protected = longest = streak = count = 0
    previous = None
    with args.trace.open() as stream:
        records = csv.reader(stream)
        next(records)
        for i, (_, obj, _, _) in enumerate(records):
            key = int(obj).to_bytes(8, "little")
            digest = hashlib.blake2b(key, digest_size=8, key=bytes([seed])).digest()
            worker = digest[0] & 1
            if worker != previous:
                streak = 0
                visits += 1
                previous = worker
            streak += 1
            count += 1
            worker0 += worker == 0
            longest = max(streak, longest)
            if streak == 8:
                long_visits += 1
                long_requests += 7
            if streak >= 8:
                long_requests += 1
                protected += 1
            if seed == 0:
                for j, start in enumerate(starts):
                    if start <= i < start + 256:
                        windows[j].append(worker * 64 + (digest[1] & 63))
    if count != 1000000:
        raise ValueError("incomplete trace")
    out.writerow((seed, count, worker0, visits, long_visits, long_requests, protected, longest))
if args.header:
    assert all(len(w) == 256 for w in windows)
    with args.header.open("w") as f:
        print("static const unsigned char trace_requests[3][256] = {", file=f)
        for window in windows:
            print("    {", file=f)
            for offset in range(0, 256, 16):
                print("        " + ", ".join(map(str, window[offset:offset+16])) + ",", file=f)
            print("    },", file=f)
        print("};", file=f)
