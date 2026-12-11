"""Validate each normal-return microbenchmark and report cycle distributions."""
import csv
from pathlib import Path
import re
from statistics import median
import sys

writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "transport", "first_call_cycles", "repeats", "min", "median", "max"))
for arg in sys.argv[1:]:
    path = Path(arg)
    text, mark, status = path.read_text().partition("RUNNER_EXIT=")
    if not (mark and status.startswith("0\n") and "CORE PASS" in text and "BSG PASS" in text
            and "[BSG-FAIL]" not in text):
        raise ValueError(f"Missing guest or runner verdict in {path}")
    rows = re.findall(r"^(MONITOR|HARDWARE)_REPEAT_HEX ([^\n]+)$", text, re.MULTILINE)
    if len(rows) != 1:
        raise ValueError(f"Expected one sample stream in {path}")
    mode, raw = rows[0]
    verdict = ("protected RPC capability, isolation and return" if mode == "MONITOR"
               else "hardware RPC matched arithmetic and private mappings")
    values = [int(x, 16) for x in raw.split()]
    if len(values) != 64 or min(values) <= 0 or "[BSG-PASS] " + verdict not in text:
        raise ValueError(f"Missing valid workload in {path}")
    first = int(re.search(r"first call\+reply cycles: (0x[0-9a-f]+)", text)[1], 16)
    last = int(re.search(r"repeat call\+reply cycles: (0x[0-9a-f]+)", text)[1], 16)
    if first <= 0 or last != values[-1]:
        raise ValueError(f"Inconsistent first or final timing in {path}")
    writer.writerow((path.stem, mode.lower(), first, len(values), min(values), median(values), max(values)))
