"""Sum the three triggered windows for each FPGA boot and phase order."""
import csv
from itertools import groupby
from pathlib import Path
import sys

here = Path(__file__).resolve().parent
with (here / "selection.txt").open() as file:
    predictions = [dict(item.split("=") for item in line.split()) for line in file]
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("boot", "pass", "ipc_cycles", "predicted_cycles", "extra_percent"))
with (here / "cycles.csv").open() as file:
    for (boot, order), rows in groupby(csv.DictReader(file), key=lambda r: (r["boot"], r["pass"])):
        ipc = chosen = 0
        windows = list(rows)
        if len(predictions) != 3 or [int(r["window"]) for r in windows] != [0, 1, 2]:
            raise ValueError("Incomplete selection or timing")
        for row, prior in zip(windows, predictions):
            ipc += int(row["ordinary_cycles"])
            chosen += int(row[f"pin{prior['previous_worker']}_cycles"])
        out.writerow((boot, order, ipc, chosen, round(100 * (chosen / ipc - 1), 3)))
