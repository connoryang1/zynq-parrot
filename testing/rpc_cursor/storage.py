"""Summarize two equal-resume cursor storage paths in a passing ABBA guest."""
import csv
from pathlib import Path
from statistics import median
import sys

from analyze import read_slots

writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "slot", "storage", "keys", "total_cycles", "median_round_trip",
                 "median_entry", "median_handler", "median_return",
                 "within_leaf_handler", "advance_leaf_handler"))
for log in map(Path, sys.argv[1:]):
    slots = read_slots(log, "BP_RPC_CURSOR_STORAGE order=MEMORY/REGISTER/REGISTER/MEMORY keys=136 ",
                       ("memory", "register", "register", "memory"))
    for slot, mode, samples in slots:
        keys = samples[1:136]
        # At key indices 7, 15, ... the cursor advances to the next leaf.
        regular = [row[2] for i, row in enumerate(keys, 1) if i % 8 != 7]
        advance = [row[2] for i, row in enumerate(keys, 1) if i % 8 == 7]
        writer.writerow((log.stem, slot, mode, len(keys), sum(row[0] for row in keys),
                         *(median(column) for column in zip(*keys)),
                         median(regular), median(advance)))
