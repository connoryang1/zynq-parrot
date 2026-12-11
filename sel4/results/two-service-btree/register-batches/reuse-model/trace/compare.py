"""Verify each FPGA replay against the generated destination stream."""
import argparse
import csv
import gzip
from itertools import groupby
from pathlib import Path
import re
import sys

folder = Path(__file__).resolve().parent
body = (folder / "trace_requests.h").read_text().split("=", 1)[1]
windows = [[int(n) for n in re.findall(r"\d+", block)]
           for block in re.findall(r"\{([^{}]+)\}", body)]
if len(windows) != 3 or any(len(w) != 256 or max(w) >= 128 for w in windows):
    raise ValueError("invalid replay header")
out = csv.writer(sys.stdout, lineterminator="\n")
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--lookahead', action='store_true')
parser.add_argument('logs', nargs='+', type=Path)
args = parser.parse_args()
columns = ("boot", "pass", "window", "visits", "online_bindings", "online_calls")
if args.lookahead:
    out.writerow(columns + ("scan_calls", "ipc_cycles", "online_cycles", "scan_cycles"))
else:
    out.writerow(columns + ("ipc_cycles", "always_bind_cycles", "online_cycles", "online_extra_percent"))
for p in args.logs:
    if p.suffix == '.gz':
        with gzip.open(p, 'rt') as f:
            text = f.read()
    else:
        text = p.read_text()
    log, _, status = text.partition("RUNNER_EXIT=")
    if not (status.startswith("0\n") and "Test suite passed." in log and "Test suite failed." not in log
            and "CORE PASS" in log and "BSG PASS" in log):
        raise ValueError(f"{p}: incomplete boot")
    rows = [tuple(map(int, r)) for r in re.findall(
        r"^SHARD_TRACE pass=(\d+) window=(\d+) mode=(\d+) calls=(\d+) protected=(\d+) bindings=(\d+) cycles=(\d+)$",
        log, re.M)]
    order = [(i,w,m) for i in range(2) for w in (range(2,-1,-1) if i else range(3))
             for m in (range(2,-1,-1) if i else range(3))]
    if [r[:3] for r in rows] != order:
        raise ValueError(f"{p}: missing or misordered passes")
    times = {}
    for i, w, m, calls, hw, binds, elapsed in rows:
        runs = [sum(1 for _ in group) for _, group in groupby(v // 64 for v in windows[w])]
        nbind = sum(n >= 8 for n in runs)
        nhardware = sum(max(0, n-7) for n in runs)
        scan_calls = sum(n for n in runs if n >= 8)
        expected = [(256, 0, 0), (256, 256, len(runs)), (256, nhardware, nbind)]
        if args.lookahead:
            expected = [(256, 0, 0), (256, nhardware, nbind), (256, scan_calls, nbind)]
        if (calls, hw, binds) != expected[m] or elapsed <= 0:
            raise ValueError(f"{p}: unexpected route")
        times[i,w,m] = elapsed
        if (i == 0 and m == 2) or (i == 1 and m == 0):
            if args.lookahead:
                out.writerow((p.stem, i, w, len(runs), nbind, nhardware, scan_calls,
                              times[i,w,0], times[i,w,1], times[i,w,2]))
                continue
            ipc, fixed, online = (times[i,w,j] for j in range(3))
            out.writerow((p.stem, i, w, len(runs), nbind, nhardware, ipc, fixed, online,
                          round(100*(online/ipc - 1), 3)))
