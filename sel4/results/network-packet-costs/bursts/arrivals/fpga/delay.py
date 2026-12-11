"""Translate measured p99 values under a fixed extra delay after every verified reply."""
import csv
from pathlib import Path
from statistics import median
import sys

with Path(__file__).with_name("results.csv").open() as stream:
    times = {(int(r["day"]), int(r["boot"]), r["mode"]): float(r["fpga_p99_ms"])
             for r in csv.DictReader(stream)}

writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("schedule", "median_saved_ms", "median_reduction_percent",
                 "median_reduction_with_1ms_percent", "median_reduction_with_5ms_percent"))
for day in (1, 2, 3):
    pairs = [(times[day, boot, "ipc"], times[day, boot, "fixed"]) for boot in (1, 2, 3)]
    difference = median(ipc - hw for ipc, hw in pairs)
    savings = [median(100 * (ipc - hw) / (ipc + delay) for ipc, hw in pairs)
               for delay in (0, 1, 5)]
    writer.writerow((day, f"{difference:.3f}", *(f"{s:.2f}" for s in savings)))
