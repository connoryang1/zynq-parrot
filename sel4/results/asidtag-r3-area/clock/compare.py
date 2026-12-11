"""Estimate core-counter frequency from added cycles and added host runtime."""
import csv
from pathlib import Path
import re
import sys

folder = Path(__file__).resolve().parent
def read_run(boot):
    text, _, status = (folder / f"frq{boot}.log").read_text().partition("RUNNER_EXIT=")
    if not (status.startswith("0\n") and "Test suite passed." in text and "CORE PASS" in text
            and "BSG PASS" in text and "Test suite failed." not in text):
        raise ValueError(f"failed boot {boot}")
    [(target, elapsed)] = re.findall(r"^CLOCK_CAL target=(\d+) elapsed=(\d+)$", text, re.M)
    [wall] = re.findall(r"ps.cpp: wall clock time\s+:\s*([0-9,]+)\s+\([^\n]*\) ns", text)
    [mtime] = re.findall(r"ps.cpp: MTIME delta \(=1/8 BP cycles\):\s*([0-9,]+)", text)
    if not 0 <= int(elapsed) - int(target) < 1000:
        raise ValueError(f"unexpected counter interval {boot}")
    return int(target), int(elapsed), int(wall.replace(",", "")), int(mtime.replace(",", ""))

out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("short_boot", "long_boot", "added_core_cycles", "added_wall_ns", "added_mtime_ticks",
              "core_MHz", "mtime_MHz", "cycles_per_mtime_tick"))
for short, long in ((1,2), (4,3), (5,6)):
    a,b = read_run(short),read_run(long)
    if a[0] != 1000000 or b[0] != 81000000:
        raise ValueError("unexpected image order")
    cycles, ns, ticks = [b[i]-a[i] for i in (1,2,3)]
    if min(cycles, ns, ticks) <= 0:
        raise ValueError("nonpositive interval")
    out.writerow((short,long,cycles,ns,ticks,round(1e3*cycles/ns,4),
                  round(1e3*ticks/ns,4),round(cycles/ticks,4)))
