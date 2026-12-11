"""Compare the isolated clients to each workload's direct control on the same boot."""
import csv
import io
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parent
sizes = here.parent / "kvapp-request-size"
sys.path.insert(0, str(sizes))
from summarize import read_boot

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
    def total(path):
        return sum(data[path].values())
    emit("btree", boot, "64 live requests", total("in-process"),
         (total("hybrid-ipc-a")+total("hybrid-ipc-b"))/2,
         (total("ordered-page-a")+total("ordered-page-b"))/2)

source = "42423bfd2b906f45a2c89458f266de0e2b9c22ce:software/results/event-report/distinct-days/fpga.csv"
contents = subprocess.check_output(["git", "show", source], cwd=here, text=True)
rows = {(int(r["rotation"]), int(r["mode"])): r for r in csv.DictReader(io.StringIO(contents))
        if r["batch"] == "2"}
for rotation in range(6):
    for interval in ("run_cycles", "lifetime_cycles"):
        emit("parser", rotation + 1, interval, *(int(rows[rotation, m][interval]) for m in range(3)))
