"""Summarize the original or corrected measurements using the same timing intervals."""
import argparse
import csv
from pathlib import Path
from statistics import mean, median
import sys


def read(path):
    with path.open() as stream:
        return list(csv.DictReader(stream))


def emit(label, units, values):
    output.writerow((label, units, len(values), *(f"{v:.4f}" for v in
                    (min(values), median(values), max(values)))))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("catalog_cycles", type=Path)
    parser.add_argument("paced_latency", type=Path)
    args = parser.parse_args()
    output = csv.writer(sys.stdout, lineterminator="\n")
    output.writerow(("metric", "units", "replicates", "min", "median", "max"))

    catalog = {}
    for row in read(args.catalog_cycles):
        key = int(row["replica"]), row["path"], int(row["pass"])
        value = int(row["batch_cycles"]) / 64
        if key in catalog or value <= 0 or value != float(row["cycles_per_call"]):
            raise ValueError(f"Invalid parser pass {key}")
        catalog[key] = value
    passes = {"local": (1, 4), "hardware": (2, 3), "monitor": (1,)}
    if set(catalog) != {(i, mode, p) for i in range(1, 4) for mode, slots in passes.items() for p in slots}:
        raise ValueError("Incomplete catalog comparison")
    costs = {}
    for mode, slots in passes.items():
        costs[mode] = [mean(catalog[i, mode, p] for p in slots) for i in range(1, 4)]
        emit(f"catalog {mode}", "cycles/parse", costs[mode])
    emit("catalog monitor minus hardware", "cycles/parse",
         [m - h for m, h in zip(costs["monitor"], costs["hardware"])])

    paced = {}
    for row in read(args.paced_latency):
        key = int(row["boot"]), row["path"], int(row["gap_cycles"])
        value = int(row["p99_cycles"])
        if key in paced or not 0 < int(row["p50_cycles"]) <= value:
            raise ValueError(f"Invalid response-time record {key}")
        paced[key] = value
    if set(paced) != {(i, path, gap) for i in range(6) for path in ("direct", "ipc", "protected")
                      for gap in (12000, 4500)}:
        raise ValueError("Incomplete paced comparison")
    for gap in (12000, 4500):
        for path in ("direct", "ipc", "protected"):
            emit(f"paced gap {gap} {path}", "p99 cycles", [paced[i, path, gap] for i in range(6)])
        emit(f"paced gap {gap} protected saving", "percent of IPC p99",
             [100 * (1 - paced[i, "protected", gap] / paced[i, "ipc", gap]) for i in range(6)])
