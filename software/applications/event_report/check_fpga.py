"""Validate complete, rotated event-report trials and summarize paired cycles."""
import argparse
import gzip
import csv
from pathlib import Path
from statistics import median
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("logs", type=Path, nargs=6)
parser.add_argument("--reports", type=int, choices=range(1, 9), default=1)
args = parser.parse_args()
cycles = {}
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("rotation", "position", "mode", "batch", "run_cycles", "lifetime_cycles"))
for trial, path in enumerate(args.logs):
    text = gzip.decompress(path.read_bytes()).decode() if path.suffix == ".gz" else path.read_text()
    text = text.replace("\r", "")
    transcript, marker, status = text.partition("RUNNER_EXIT=")
    if not (marker and status.startswith("0\n") and "Test suite passed." in transcript
            and "CORE PASS" in transcript and "BSG PASS" in transcript and "Test suite failed" not in text):
        raise ValueError(f"invalid guest verdict in {path}")
    rows = [dict(item.split("=") for item in line.split()[1:]) for line in transcript.splitlines()
            if line.startswith("EVENT_REPORT ")]
    if len(rows) != 6:
        raise ValueError(f"missing application runs in {path}")
    for pos, (offset, row) in enumerate(zip((0, 1, 5, 2, 4, 3), rows)):
        r = {k:int(v) for k,v in row.items()}
        mode, index = divmod((trial + offset) % 6, 2)
        batch = 1 + index
        records = 64 * args.reports
        calls = records // batch
        if ((r["mode"], r["batch"], r["pos"], r["records"], r["calls"]) != (mode,batch,pos,records,calls)
                or r["software"] != (calls + 2 if mode == 1 else 0)
                or r["hardware"] != (calls + 2 if mode == 2 else 0)
                or not 0 < r["run"] <= r["lifetime"]):
            raise ValueError(f"invalid phase {r}")
        cycles[trial,mode,batch] = r
        writer.writerow((trial,pos,mode,batch,r["run"],r["lifetime"]))
for batch in (1,2):
    for field in ("run","lifetime"):
        ratios = [cycles[i,1,batch][field]/cycles[i,2,batch][field] for i in range(6)]
        print(f"batch {batch} {field} IPC/protected {median(ratios):.4f} "
              f"[{min(ratios):.4f}, {max(ratios):.4f}]", file=sys.stderr)
    processing_saved = []
    outside_cost = []
    total_saved = []
    for trial in range(6):
        ipc = cycles[trial, 1, batch]
        rpc = cycles[trial, 2, batch]
        saved = ipc["run"] - rpc["run"]
        extra = (rpc["lifetime"] - rpc["run"]) - (ipc["lifetime"] - ipc["run"])
        processing_saved.append(saved)
        outside_cost.append(extra)
        total_saved.append(saved - extra)
    for label, values in (("processing cycles saved", processing_saved),
                          ("extra cycles outside processing", outside_cost),
                          ("lifetime cycles saved", total_saved)):
        print(f"batch {batch} {label} median {median(values):.1f} "
              f"[{min(values)}, {max(values)}]", file=sys.stderr)
