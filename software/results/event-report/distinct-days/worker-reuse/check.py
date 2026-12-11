"""Check the six rotated FPGA runs and emit one total per eight-day policy."""
import csv
import gzip
from statistics import median
import sys
from pathlib import Path

root = Path(__file__).resolve().parent
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("rotation", "position", "transport", "workers", "parser_calls", "run_cycles", "lifetime_cycles"))
totals = {}
fresh_intervals = {}
for rotation in range(6):
    with gzip.open(root / f"pool{rotation}.log.gz", "rt") as f:
        transcript, marker, status = f.read().partition("RUNNER_EXIT=")
    if not (marker and status.startswith("0\n") and all(
            verdict in transcript for verdict in ("Test suite passed.", "CORE PASS", "BSG PASS"))
            and "Test suite failed" not in transcript):
        raise ValueError(f"invalid runner verdict for rotation {rotation}")
    epochs = iter([dict((k, int(v)) for k, v in (item.split("=") for item in line.split()[1:]))
                   for line in transcript.splitlines() if line.startswith("EVENT_REPORT ")])
    for pos, offset in enumerate((0, 1, 5, 2, 4, 3)):
        transport, reuse = divmod((offset + rotation) % 6, 2)
        days = 8 if reuse else 1
        processing = lifetime = calls = 0
        for first in range(0, 8, days):
            row = next(epochs)
            expected = dict(pos=pos, mode=transport, batch=2, first_day=first,
                            records=64 * days, calls=32 * days,
                            software=(32 * days + 2) if transport == 1 else 0,
                            hardware=(32 * days + 2) if transport == 2 else 0)
            if any(row[k] != v for k, v in expected.items()) or not 0 < row["run"] < row["lifetime"]:
                raise ValueError(f"unexpected epoch in rotation {rotation}: {row}")
            if days == 1:
                fresh_intervals[rotation, transport, first] = (row["run"], row["lifetime"] - row["run"])
            processing += row["run"]
            lifetime += row["lifetime"]
            calls += row["calls"]
        totals[rotation, transport, days] = lifetime
        out.writerow((rotation, pos, ("direct", "ipc", "protected")[transport],
                      8 // days, calls, processing, lifetime))
    if next(epochs, None) is not None:
        raise ValueError(f"extra results for rotation {rotation}")

def savings(baseline, candidate):
    paired = [100 * (1 - totals[(boot,) + candidate] / totals[(boot,) + baseline]) for boot in range(6)]
    return f"{median(paired):.2f}% [{min(paired):.2f}, {max(paired):.2f}]"


for mode, name in enumerate(("direct", "ordinary IPC", "protected RPC")):
    print(f"Reuse savings, {name}: {savings((mode, 1), (mode, 8))}", file=sys.stderr)
for days in (1, 8):
    print(f"RPC savings over IPC, {days} days per worker: {savings((1, days), (2, days))}",
          file=sys.stderr)

first_extra = []
later_extra = []
processing_saved = []
outside_extra = []
for boot in range(6):
    extra = []
    saved = 0
    for day in range(8):
        ipc_run, ipc_outside = fresh_intervals[boot, 1, day]
        rpc_run, rpc_outside = fresh_intervals[boot, 2, day]
        extra.append(rpc_outside - ipc_outside)
        saved += ipc_run - rpc_run
    first_extra.append(extra[0])
    later_extra.append(sum(extra[1:]) / 7)
    processing_saved.append(saved)
    outside_extra.append(sum(extra))
for label, values in (("First fresh worker, extra cycles outside processing", first_extra),
                      ("Mean of next seven fresh workers, extra cycles outside processing", later_extra),
                      ("Eight fresh workers, processing cycles saved", processing_saved),
                      ("Eight fresh workers, extra cycles outside processing", outside_extra)):
    print(f"{label}: {median(values):,.0f} [{min(values):,.0f}, {max(values):,.0f}]", file=sys.stderr)
