"""Verify paired two-client lookup phases and report service throughput."""
import csv
import re
import sys
from pathlib import Path

pattern = re.compile(r"^KV_TWO_CLIENT phase=(\d+) hardware=(\d+) owner=(\d+) peer=(\d+) cycles=(\d+)$", re.M)
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "ipc_first", "protected_first", "protected_second", "ipc_last",
                 "ipc_cycles_per_lookup", "protected_cycles_per_lookup", "ipc_over_protected"))
for name in sys.argv[1:]:
    path = Path(name)
    text, marker, status = path.read_text().partition("RUNNER_EXIT=")
    if not (marker and status.startswith("0\n") and "CORE PASS" in text and "BSG PASS" in text
            and "Test suite passed." in text and "Test suite failed." not in text):
        raise ValueError(f"missing passing boot {name}")
    rows = [tuple(map(int, r)) for r in pattern.findall(text)]
    if ([r[:4] for r in rows] != [(p, int(p in (1,2)), 32, 32) for p in range(4)]
            or any(r[4] <= 0 for r in rows)):
        raise ValueError(f"incomplete phases or replies in {name}")
    a,b,c,d = [row[4] for row in rows]
    writer.writerow((path.stem, a, b, c, d, (a+d)/128, (b+c)/128, round((a+d)/(b+c), 6)))
