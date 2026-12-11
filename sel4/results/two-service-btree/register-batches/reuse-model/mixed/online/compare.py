"""Validate route counts and compare complete executions within each pass."""
import argparse
import csv
from pathlib import Path
import re
import sys

pattern = re.compile(r"^SHARD_ONLINE pass=(\d+) shape=(\d+) mode=(\d+) calls=(\d+) "
                     r"protected=(\d+) bindings=(\d+) cycles=(\d+)$", re.M)
visits = [(2, 16, 4, 12, 16, 2, 12, 4), (1, 1, 1, 31, 31, 1, 1, 1)]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--decision-cost", action="store_true",
                    help="report the extra cost per visit that would erase the known-length advantage")
parser.add_argument("logs", nargs="+")
args = parser.parse_args()
out = csv.writer(sys.stdout, lineterminator="\n")
if args.decision_cost:
    out.writerow(("boot", "pass", "shape", "visits", "best_alternative",
                  "known_cycles", "alternative_cycles", "break_even_extra_cycles_per_visit"))
else:
    out.writerow(("boot", "pass", "shape", "ipc", "always_bind", "known_length", "online",
                  "online_saving_vs_ipc_percent", "online_saving_vs_always_bind_percent"))
for name in args.logs:
    path = Path(name)
    log, _, status = path.read_text().partition("RUNNER_EXIT=")
    if not (status.startswith("0\n") and "Test suite passed." in log and "Test suite failed." not in log
            and "CORE PASS" in log and "BSG PASS" in log):
        raise ValueError(f"{path}: failed guest or runner")
    rows = [tuple(map(int, r)) for r in pattern.findall(log)]
    order = [(p, s, m) for p in range(2) for s in ((1,0) if p else (0,1))
             for m in (range(3,-1,-1) if p else range(4))]
    if [r[:3] for r in rows] != order:
        raise ValueError(f"{path}: unexpected phase order")
    times = {}
    for p, shape, mode, count, hw, binds, cycles in rows:
        runs = visits[shape]
        long = [n for n in runs if n >= 8]
        routes = [(0, 0), (sum(runs), len(runs)), (sum(long), len(long)),
                  (sum(n - 7 for n in long), len(long))]
        if count != sum(runs) or (hw, binds) != routes[mode] or cycles <= 0:
            raise ValueError(f"{path}: invalid route counts or timing")
        times[p, shape, mode] = cycles
    for p in range(2):
        for shape in range(2):
            ipc, fixed, known, online = [times[p, shape, m] for m in range(4)]
            if args.decision_cost:
                alternatives = {"ipc": ipc, "always_bind": fixed, "online": online}
                best = min(alternatives, key=alternatives.get)
                nvisits = len(visits[shape])
                out.writerow((path.stem, p, shape, nvisits, best, known, alternatives[best],
                              (alternatives[best] - known) / nvisits))
                continue
            out.writerow((path.stem, p, shape, ipc, fixed, known, online,
                          round(100*(1-online/ipc), 3), round(100*(1-online/fixed), 3)))
