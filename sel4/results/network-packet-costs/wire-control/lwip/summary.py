"""Verify completeness and summarize host-observed round-trip times."""
import csv
from pathlib import Path
from statistics import median
import sys

with Path(__file__).with_name("rtt.csv").open() as stream:
    rows = list(csv.DictReader(stream))
orders = ((64, 512, 1400), (512, 1400, 64), (1400, 64, 512))
expected = [(r, n, i) for r, order in enumerate(orders, 1) for n in order for i in range(64)]
if [(int(r["round"]), int(r["payload_bytes"]), int(r["sample"])) for r in rows] != expected:
    raise ValueError("missing or reordered sample")
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("inner_payload_bytes", "samples", "round1_median_ms", "round2_median_ms",
                 "round3_median_ms", "median_of_round_medians_ms"))
for size in orders[0]:
    medians = [median(int(r["rtt_ns"]) for r in rows if int(r["round"]) == trial
                      and int(r["payload_bytes"]) == size) / 1e6 for trial in range(1, 4)]
    writer.writerow((size, 192, *(f"{v:.3f}" for v in (*medians, median(medians)))))
