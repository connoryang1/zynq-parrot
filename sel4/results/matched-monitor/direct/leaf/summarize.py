"""Verify the completed guest runs and emit elapsed cycles per 64 checked replies."""
import argparse
import csv
from pathlib import Path
import re
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--directory", type=Path, default=Path(__file__).resolve().parent)
parser.add_argument("--prefix", default="batch")
args = parser.parse_args()
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("replica", "path", "pass", "batch_cycles", "cycles_per_call"))
for replica in (1, 2, 3):
    for guest, marker, routes, verdict in (
        ("pair", "LOCAL_HW_HW_LOCAL", ("local", "hardware", "hardware", "local"),
         "hardware RPC matched arithmetic and private mappings"),
        ("mon", "MONITOR", ("monitor",), "protected RPC capability, isolation and return"),
    ):
        path = args.directory / f"{args.prefix}{guest}{replica}.log"
        body, exit_marker, status = path.read_text().partition("RUNNER_EXIT=")
        if not (exit_marker and status.startswith("0\n") and "CORE PASS" in body
                and "BSG PASS" in body and f"[BSG-PASS] {verdict}" in body
                and "[BSG-FAIL]" not in body):
            raise ValueError(f"Incomplete or failed run in {path}")
        rows = re.findall(rf"^BATCH64_{marker} (.+)$", body, re.MULTILINE)
        if len(rows) != 1:
            raise ValueError(f"Expected one batch result in {path}")
        counts = [int(item, 16) for item in rows[0].split()]
        if len(counts) != len(routes) or min(counts) <= 0:
            raise ValueError(f"Invalid batch results in {path}")
        for index, (route, count) in enumerate(zip(routes, counts), 1):
            writer.writerow((replica, route, index, count, count / 64))
