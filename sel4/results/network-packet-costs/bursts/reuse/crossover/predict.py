"""Forecast whole-pass protected minus ordinary cycles before measuring the new guest."""
import csv
import sys
from pathlib import Path
from statistics import median

root = Path(__file__).resolve().parent
with (root.parent / "cycles.csv").open() as src:
    measurements = list(csv.DictReader(src))
fits = []
for boot in sorted({r["boot"] for r in measurements}):
    gap = {int(r["calls_per_binding"]): int(r["protected_elapsed"]) - int(r["ipc_elapsed"])
           for r in measurements if r["boot"] == boot}
    # Two pooled passes, 32 calls in total. The endpoint schedules charge 16 or 2 binds.
    binding = (gap[2] - gap[16]) / 14
    saving = (2 * binding - gap[16]) / 32
    fits.append((binding, saving))
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("calls_per_binding", "pooled_calls", "pooled_bindings", "predicted_extra_cycles", "winner"))
for interval in (4, 5, 6, 10):
    calls = 120
    bindings = calls // interval
    gap = median(bindings * binding - calls * saving for binding, saving in fits)
    out.writerow((interval, calls, bindings, round(gap, 2), "IPC" if gap > 0 else "protected"))
