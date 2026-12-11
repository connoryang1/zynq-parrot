"""Give ordinary IPC the cheaper measured implementation for every request width."""
import csv
from itertools import groupby
from pathlib import Path
import sys

source = Path(__file__).with_name("per-size.csv")
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "hybrid_ipc_cycles", "best_by_size_ipc_cycles",
                 "protected_cycles", "protected_saving_percent", "protected_winning_sizes"))
with source.open() as data:
    for boot, group in groupby(csv.DictReader(data), key=lambda row: row["boot"]):
        rows = list(group)
        if [int(row["keys"]) for row in rows] != list(range(1, 9)):
            raise ValueError(f"Incomplete request width coverage in {boot}")
        if any(int(row["requests"]) != 16 for row in rows):
            raise ValueError(f"Unequal request counts in {boot}")
        hybrid = [int(row["hybrid_ipc_cycles"]) for row in rows]
        best = [min(h, int(row["shared_page_ipc_cycles"])) for h, row in zip(hybrid, rows)]
        protected = [int(row["protected_cycles"]) for row in rows]
        saving = 100 * (1 - sum(protected) / sum(best))
        wins = sum(p < b for p, b in zip(protected, best))
        writer.writerow((boot, sum(hybrid), sum(best), sum(protected), f"{saving:.3f}", wins))
