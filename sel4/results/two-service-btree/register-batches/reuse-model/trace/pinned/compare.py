"""Verify that every request to the chosen worker used its protected binding."""
import argparse
import csv
from pathlib import Path
import re
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--header", type=Path, default=Path(__file__).resolve().parent.parent / "trace_requests.h")
parser.add_argument("logs", nargs="+", type=Path)
args = parser.parse_args()
header = args.header.read_text()
windows = [[int(n) for n in re.findall(r"\d+", body)]
           for body in re.findall(r"\{([^{}]+)\}", header.split("=", 1)[1])]
if len(windows) != 3 or any(len(w) != 256 or max(w) >= 128 for w in windows):
    raise ValueError("unexpected replay header")
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("boot","pass","window","calls_worker0","calls_worker1","ordinary_cycles",
              "pin0_cycles","pin1_cycles"))
for path in args.logs:
    log, _, status = path.read_text().partition("RUNNER_EXIT=")
    if not (status.startswith("0\n") and "Test suite passed." in log and "Test suite failed." not in log
            and "CORE PASS" in log and "BSG PASS" in log):
        raise ValueError(f"{path}: failed boot")
    rows = [tuple(map(int, r)) for r in re.findall(
        r"^SHARD_PIN pass=(\d+) window=(\d+) mode=(\d+) calls=(\d+) protected=(\d+) cycles=(\d+)$",
        log,re.M)]
    order = [(p,w,m) for p in range(2) for w in (range(2,-1,-1) if p else range(3))
             for m in (range(2,-1,-1) if p else range(3))]
    if [r[:3] for r in rows] != order:
        raise ValueError(f"{path}: incomplete or misordered passes")
    times = {}
    for p, w, m, count, hw, elapsed in rows:
        n0 = sum(request < 64 for request in windows[w])
        if count != 256 or hw != (0, n0, 256-n0)[m] or elapsed <= 0:
            raise ValueError(f"{path}: route or timing mismatch")
        times[p,w,m] = elapsed
    for p in range(2):
        for w, seq in enumerate(windows):
            n0 = sum(request < 64 for request in seq)
            out.writerow((path.stem,p,w,n0,len(seq)-n0,*(times[p,w,m] for m in range(3))))
