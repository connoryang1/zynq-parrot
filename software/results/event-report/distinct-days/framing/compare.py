"""Verify FPGA format comparisons and emit each complete eight-day worker interval."""
import csv
import gzip
from pathlib import Path
import sys
from statistics import median

root = Path(__file__).resolve().parent
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("boot", "position", "transport", "format", "processing", "lifetime"))
totals = {}
for boot in range(6):
    with gzip.open(root / f"frame{boot}.log.gz", "rt") as f:
        text, marker, status = f.read().partition("RUNNER_EXIT=")
    assert marker and status.startswith("0\n") and "Test suite failed" not in text
    assert all(tag in text for tag in ("Test suite passed.", "CORE PASS", "BSG PASS"))
    rows = [line.split()[1:] for line in text.splitlines() if line.startswith("EVENT_REPORT ")]
    assert len(rows) == 6
    for pos, (offset, fields) in enumerate(zip((0, 1, 5, 2, 4, 3), rows)):
        row = {k: int(v) for k, v in (item.split("=") for item in fields)}
        mode, fmt = divmod((boot + offset) % 6, 2)
        assert (row["pos"], row["mode"], row["framing"]) == (pos, mode, fmt + 1)
        assert (row["records"], row["calls"]) == (512, 256)
        assert row["software"] == (258 if mode == 1 else 0)
        assert row["hardware"] == (258 if mode == 2 else 0)
        assert 0 < row["run"] < row["lifetime"]
        totals[boot, mode, fmt] = row
        out.writerow((boot, pos, ("local", "ipc", "protected")[mode],
                      ("newline", "lengths")[fmt], row["run"], row["lifetime"]))
for name, baseline, candidate in (
        ("local lengths vs newline", (0, 0), (0, 1)),
        ("IPC lengths vs newline", (1, 0), (1, 1)),
        ("protected lengths vs newline", (2, 0), (2, 1)),
        ("protected vs IPC with newline", (1, 0), (2, 0)),
        ("protected vs IPC with lengths", (1, 1), (2, 1))):
    for field in ("run", "lifetime"):
        savings = [100 * (1 - totals[(i,) + candidate][field] / totals[(i,) + baseline][field])
                   for i in range(6)]
        print(f"{name}, {field} savings: {median(savings):.2f}% "
              f"[{min(savings):.2f}, {max(savings):.2f}]", file=sys.stderr)
