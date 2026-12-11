"""Check all rotated modes and compare processing time for the same 512 records."""
import csv
import gzip
from pathlib import Path
from statistics import median
import sys

folder = Path(__file__).resolve().parent
metrics = {}
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("rotation", "plain", "local_adapter", "ipc", "protected"))
for boot in range(6):
    with gzip.open(folder / f"local{boot}.log.gz", "rt") as f:
        transcript, marker, status = f.read().partition("RUNNER_EXIT=")
    assert marker and status.startswith("0\n") and "Test suite failed" not in transcript
    assert all(tag in transcript for tag in ("Test suite passed.", "CORE PASS", "BSG PASS"))
    rows = [line.split() for line in transcript.splitlines()
            if line.startswith(("EVENT_REPORT ", "PLAIN_LOCAL "))]
    assert len(rows) == 6
    times = {}
    for pos, (offset, fields) in enumerate(zip((0, 1, 5, 2, 4, 3), rows)):
        condition = (offset + boot) % 6
        row = {k: int(v) for k, v in (item.split("=") for item in fields[1:])}
        assert row["pos"] == pos and row["records"] == 512 and row["run"] > 0
        if condition == 0:
            assert fields[0] == "PLAIN_LOCAL" and row["reports"] == 8
        else:
            mode, batch = condition // 2, 1 + condition % 2
            calls = 512 // batch
            assert fields[0] == "EVENT_REPORT" and row["mode"] == mode and row["batch"] == batch
            assert row["calls"] == calls and row["lifetime"] >= row["run"]
            assert row["software"] == (calls + 2 if mode == 1 else 0)
            assert row["hardware"] == (calls + 2 if mode == 2 else 0)
        times[condition] = row["run"]
    plain, adapter, ipc, rpc = (times[i] for i in (0, 1, 3, 5))
    assert ipc > adapter and ipc > plain
    out.writerow((boot, plain, adapter, ipc, rpc))
    for label, ratio in (("local adapter premium over plain", adapter / plain - 1),
                         ("IPC premium over plain", ipc / plain - 1),
                         ("protected premium over plain", rpc / plain - 1),
                         ("protected premium over local adapter", rpc / adapter - 1),
                         ("saving vs IPC", 1 - rpc / ipc),
                         ("fraction of IPC premium over local adapter removed", (ipc - rpc) / (ipc - adapter)),
                         ("fraction of IPC premium over plain removed", (ipc - rpc) / (ipc - plain))):
        metrics.setdefault(label, []).append(100 * ratio)
for label, values in metrics.items():
    print(f"{label}: {median(values):.2f}% [{min(values):.2f}, {max(values):.2f}]", file=sys.stderr)
