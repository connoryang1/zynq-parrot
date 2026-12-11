"""Run the four event-report conditions in counterbalanced positions."""
import csv
from pathlib import Path
import subprocess
import sys

build = Path(sys.argv[1]).resolve()
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("trial", "position", "route", "batch", "calls", "processing_ns", "lifetime_ns"))
cases = (("direct", 1), ("direct", 2), ("process", 1), ("process", 2))
for trial in range(12):
    for position, shift in enumerate((0, 1, 3, 2)):
        route, batch = cases[(trial + shift) % 4]
        cmd = [build / "event-report", build / "prpc-worker", build / "event-plugin.so",
               route, str(batch)]
        values = subprocess.check_output(cmd, text=True).strip().split(",")
        if values[:3] != [route, str(batch), str(64 // batch)]:
            raise ValueError("unexpected report result")
        processing, lifetime = map(int, values[3:])
        if not 0 < processing <= lifetime:
            raise ValueError("invalid timing intervals")
        writer.writerow((trial, position, *values))
