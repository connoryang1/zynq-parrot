"""Compare the isolated clients to each workload's direct control on the same boot."""
import argparse
import csv
import io
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parent
sizes = here.parent / "kvapp-request-size"
sys.path.insert(0, str(sizes))
from summarize import read_boot

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--btree-sizes", action="store_true",
                    help="report mean cycles per complete B+tree request at each size")
args = parser.parse_args()

writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("workload", "boot", "interval", "direct", "ipc", "protected",
                 "protected_extra_percent_vs_direct", "ipc_extra_percent_vs_direct",
                 "ipc_overhead_removed_percent"))


def emit(workload, boot, interval, direct, ipc, protected):
    if ipc <= direct:
        raise ValueError(f"{workload} boot {boot} has no positive IPC overhead")
    writer.writerow((workload, boot, interval, direct, ipc, protected,
                     f"{100*(protected/direct-1):.3f}", f"{100*(ipc/direct-1):.3f}",
                     f"{100*(ipc-protected)/(ipc-direct):.3f}"))


folder = sizes / "four-key-copied/register-ipc/shared-page/matched"
for boot in range(1, 4):
    paths = ("hybrid-ipc-a", "ordered-page-a", "ordered-page-b", "hybrid-ipc-b",
             "page-ipc-b", "page-late")
    data = read_boot(folder / f"page{boot}.log", paths, first_ipc="page-ipc-a")
    def compare(interval, sizes, requests):
        def cycles(path):
            total = sum(data[path][size] for size in sizes)
            return total if requests == 1 else total / requests
        emit("btree", boot, interval, cycles("in-process"),
             (cycles("hybrid-ipc-a") + cycles("hybrid-ipc-b")) / 2,
             (cycles("ordered-page-a") + cycles("ordered-page-b")) / 2)

    if args.btree_sizes:
        for size in range(1, 9):
            compare(f"{size} keys/request", [size], 8)
    else:
        # Report the original whole-pass interval.
        compare("64 live requests", range(1, 9), 1)

if args.btree_sizes:
    sys.exit(0)

source = "42423bfd2b906f45a2c89458f266de0e2b9c22ce:software/results/event-report/distinct-days/fpga.csv"
contents = subprocess.check_output(["git", "show", source], cwd=here, text=True)
rows = {(int(r["rotation"]), int(r["mode"])): r for r in csv.DictReader(io.StringIO(contents))
        if r["batch"] == "2"}
for rotation in range(6):
    for interval in ("run_cycles", "lifetime_cycles"):
        emit("parser", rotation + 1, interval, *(int(rows[rotation, m][interval]) for m in range(3)))
