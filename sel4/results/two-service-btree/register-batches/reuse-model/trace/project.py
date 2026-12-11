"""Map ordered object IDs to two workers and emit three fixed FPGA replay windows."""
import argparse
import csv
import hashlib
from pathlib import Path
import sys

def placement(seed, destinations):
    # Learn the fixed worker on the prefix. Every decision uses only prior requests.
    split, width, cutoff = 500000, 256, 169
    fixed = int(sum(destinations[:split]) > split // 2)
    bins = [(0, 0), (0, 0)]  # selected windows and qualifying windows by rule
    hit_counts = [0, 0]
    eligible = tested = 0
    for start in range(split, len(destinations) - width + 1, width):
        prev1 = sum(destinations[start-width:start])
        next1 = sum(destinations[start:start+width])
        prior_worker = int(prev1 > width // 2)
        prev_counts = (width - prev1, prev1)
        observed = (width - next1, next1)
        tested += 1
        eligible += max(observed) >= cutoff
        for rule, choice in enumerate((prior_worker, fixed)):
            if prev_counts[choice] < cutoff:
                continue
            selected, successes = bins[rule]
            bins[rule] = (selected + 1, successes + (observed[choice] >= cutoff))
            hit_counts[rule] += observed[choice]
    for rule, label in enumerate(("previous_window_worker", "fixed_training_worker")):
        selected, successes = bins[rule]
        yield (seed, label, fixed, tested, eligible, selected, successes,
                               hit_counts[rule], selected * width)


parser = argparse.ArgumentParser()
parser.add_argument("trace", type=Path)
parser.add_argument("--header", type=Path)
parser.add_argument("--placement", type=Path,
                    help="write a chronological comparison of destination-share predictions")
args = parser.parse_args()
expected = "cf4d37d041569bb30c3bc32b7b54dd40b40438c53ee72e4919acf810063d189a"
if hashlib.sha256(args.trace.read_bytes()).hexdigest() != expected:
    raise ValueError("expected pinned libCacheSim cluster52 CSV sample")
windows = [[], [], []]
starts = [0, 500000, 1000000 - 256]
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("seed", "requests", "worker0", "visits", "visits_at_least_8",
              "requests_in_long_visits", "requests_from_eighth_on", "longest_visit"))
placement_rows = []
for seed in range(3):
    worker0 = visits = long_visits = long_requests = protected = longest = streak = count = 0
    previous = None
    destinations = bytearray()
    with args.trace.open() as stream:
        records = csv.reader(stream)
        next(records)
        for i, (_, obj, _, _) in enumerate(records):
            key = int(obj).to_bytes(8, "little")
            digest = hashlib.blake2b(key, digest_size=8, key=bytes([seed])).digest()
            worker = digest[0] & 1
            if args.placement:
                destinations.append(worker)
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
    if args.placement:
        placement_rows.extend(placement(seed, destinations))
if args.placement:
    with args.placement.open("w") as f:
        table = csv.writer(f, lineterminator="\n")
        table.writerow(("seed", "rule", "training_majority_worker", "test_windows",
                        "windows_with_any_worker_at_cutoff", "selected_windows",
                        "selected_worker_reaches_cutoff", "selected_worker_calls", "selected_calls"))
        table.writerows(placement_rows)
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
