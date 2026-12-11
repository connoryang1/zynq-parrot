"""Run the JSON quote application in four counterbalanced positions."""
import argparse
import csv
import itertools
import json
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("build", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--batch-size", type=int, choices=(16, 64), default=16)
parser.add_argument("--streams", type=int, choices=(1, 2, 32), default=1)
parser.add_argument("--include-batch16", action="store_true",
                    help="measure batches of 1, 16 and 64 in the same 64-capacity build")
args = parser.parse_args()
if args.include_batch16 and args.batch_size != 64:
    parser.error("--include-batch16 requires --batch-size 64")
records = 64 * args.streams
args.output.mkdir(parents=True, exist_ok=True)
build = args.build.resolve()

# Python's native JSON and integers supply an independent end-to-end oracle.
items = [(0,1),(1,2),(2,3),(3,4),(4,5),(5,6),(6,7),(7,8),
         (1,3),(2,5),(3,7),(4,9),(5,2),(6,4),(7,6),(0,8)]
prices = [125,269,309,421,503,619,709,823]
index = digest = size = 0
for i in range(64):
    request = json.dumps(items[index], separators=(",", ":")) + "\n"
    size += len(request)
    sku, quantity = json.loads(request)
    cents = prices[sku] * quantity
    reply = json.dumps({"cents": cents}, separators=(",", ":"))
    for byte in reply.encode():
        digest = (31 * digest + byte) % (1 << 64)
    index = (i + 1 + cents) % len(items)

batches = (1, 16, 64) if args.include_batch16 else (1, args.batch_size)
conditions = list(itertools.product(("direct", "process"), batches))
order = (0, 1, 5, 2, 4, 3) if args.include_batch16 else (0, 1, 3, 2)
trials_per_condition = 12 if args.include_batch16 else 8
with (args.output / "native.csv").open("x") as trials, (args.output / "intervals.csv").open("x") as times:
    totals = csv.writer(trials, lineterminator="\n")
    intervals = csv.writer(times, lineterminator="\n")
    totals.writerow("trial position path batch requests calls in_bytes out_bytes digest setup_ns run_ns cleanup_ns lifetime_ns".split())
    intervals.writerow("trial path batch call interval_ns".split())
    for trial in range(trials_per_condition):
        for position, offset in enumerate(order):
            path, batch = conditions[(trial + offset) % len(conditions)]
            lines = subprocess.check_output([build / "json-quote", build / "prpc-worker",
                build / "quote-plugin.so", path, str(batch)], text=True).splitlines()
            summary, samples = (line.split(",") for line in lines)
            observed = [int(n) for n in summary[1:7]]
            assert summary[0] == path and observed == [batch, records, records//batch, size * args.streams, 512 * args.streams, digest]
            durations = list(map(int, samples))
            assert len(durations) == records//batch and min(durations) > 0
            setup, elapsed, cleanup, lifetime = map(int, summary[7:])
            assert lifetime >= setup + elapsed + cleanup and elapsed >= sum(durations)
            totals.writerow([trial, position, *summary])
            intervals.writerows((trial, path, batch, i, ns) for i, ns in enumerate(durations))
