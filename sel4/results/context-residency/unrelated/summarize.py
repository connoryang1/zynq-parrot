"""Report the paired change in elapsed cycles for each population and phase order."""
import csv
import gzip
import re
import sys
from pathlib import Path

routes = (0, 1, 1, 0, 1, 0, 0, 1)
row = re.compile(r"^KV_BACKGROUND phase=(\d+) hardware=(\d+) gets=(\d+) chunks=(\d+) "
                 r"cycles=(\d+) peer_cycles=(\d+)$", re.M)
output = csv.writer(sys.stdout, lineterminator="\n")
output.writerow(("run", "order", "interval", "ipc_cycles", "protected_cycles", "pct_change"))
for arg in sys.argv[1:]:
    path = Path(arg)
    read = gzip.open if path.suffix == ".gz" else open
    with read(path, "rt") as source:
        log, _, exit_code = source.read().partition("RUNNER_EXIT=")
    if not exit_code.startswith("0\n") or not re.search(
            r"Test suite passed\..*CORE PASS.*BSG PASS", log, re.S):
        raise ValueError(f"{arg}: incomplete run")
    samples = [tuple(map(int, fields)) for fields in row.findall(log)]
    if [r[:4] for r in samples] != [(i, hw, 32, 32) for i, hw in enumerate(routes)]:
        raise ValueError(f"{arg}: incomplete or unexpected phases")
    if not all(0 < r[5] <= r[4] for r in samples):
        raise ValueError(f"{arg}: peer interval is outside the joint interval")
    for order, phases in (("IPC first", samples[:4]), ("RPC first", samples[4:]), ("both", samples)):
        for col, interval in ((4, "joint"), (5, "peer")):
            ipc, hw = (sum(r[col] for r in phases if r[1] == route) for route in (0, 1))
            output.writerow((path.name.split(".")[0], order, interval, ipc, hw, round(100*(hw/ipc-1), 3)))
