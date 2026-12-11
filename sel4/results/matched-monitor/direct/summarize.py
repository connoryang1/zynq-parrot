"""Validate each guest's four sample groups and report their median call latencies."""
import csv
from pathlib import Path
import re
from statistics import median
import sys

writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "local_first", "protected_first", "protected_second", "local_last",
                 "local_pooled", "protected_pooled", "extra_cycles"))
for arg in sys.argv[1:]:
    path = Path(arg)
    text, mark, status = path.read_text().partition("RUNNER_EXIT=")
    if not (mark and status.startswith("0\n") and "CORE PASS" in text and "BSG PASS" in text
            and "[BSG-PASS] hardware RPC matched arithmetic and private mappings" in text
            and "[BSG-FAIL]" not in text):
        raise ValueError(f"Missing guest or runner verdict in {path}")
    rows = re.findall(r"^(LOCAL|BANKED)_HEX (.+)$", text, re.MULTILINE)
    if [r[0] for r in rows] != ["LOCAL", "BANKED", "BANKED", "LOCAL"]:
        raise ValueError(f"Unexpected sample order in {path}")
    groups = [[int(word, 16) for word in raw.split()] for _, raw in rows]
    if any(len(group) != 64 or min(group) <= 0 for group in groups):
        raise ValueError(f"Incomplete or invalid timing samples in {path}")
    local = median(groups[0] + groups[3])
    protected = median(groups[1] + groups[2])
    writer.writerow([path.stem, *map(median, groups), local, protected, protected - local])
