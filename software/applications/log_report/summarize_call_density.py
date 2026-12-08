"""Summarize paired host trials and the retained four FPGA rotations."""
import csv
from pathlib import Path
from statistics import median

results = Path(__file__).resolve().parents[2] / "results"
with (results / "call-density/native.csv").open() as source:
    host = list(csv.DictReader(source))
with (results / "persistent/sequences.csv").open() as source:
    board = [r for r in csv.DictReader(source) if r["requests"] == "8"]

cases = sorted({r["case"] for r in board}, key=lambda name: int(name.split("-")[-1]))
assert len(cases) == 3 and len(board) == 48 and len(host) == 108
for case in cases:
    print(case)
    for profile in ("fine", "narrow", "wide"):
        calls, ratios = set(), []
        for trial in range(6):
            rows = [r for r in host if (r["case"], r["profile"], r["trial"]) ==
                    (case, profile, str(trial))]
            assert len(rows) == 2
            durations = {}
            for r in rows:
                assert r["requests"] == r["verified"] == "8" and int(r["calls"]) % 8 == 0
                assert int(r["total_ns"]) == sum(int(r[f]) for f in
                                                 ("startup_ns", "run_ns", "cleanup_ns"))
                calls.add(int(r["calls"]) // 8)
                durations[r["path"]] = int(r["total_ns"])
            ratios.append(durations["process"] / durations["direct"])
        assert len(calls) == 1
        print(f"  host {profile}: {calls.pop()} calls/request, median process/direct "
              f"{median(ratios):.2f}x (range {min(ratios):.2f}-{max(ratios):.2f})")

    premiums, recovered = [], []
    for trial in range(4):
        rows = [r for r in board if r["case"] == case and r["trial"] == str(trial)]
        assert len(rows) == 4 and all(r["verified"] == "8" for r in rows)
        totals = {r["path"]: int(r["total_cycles"]) for r in rows}
        direct, hardware = totals["direct"], totals["hardware"]
        ipc = min(totals["ipc-narrow"], totals["ipc-wide"])
        assert ipc > direct
        premiums.append(100 * (hardware - direct) / direct)
        recovered.append(100 * (ipc - hardware) / (ipc - direct))
    print(f"  FPGA hardware premium: {median(premiums):.2f}% over direct; "
          f"IPC premium recovered {median(recovered):.2f}% "
          f"(range {min(recovered):.2f} to {max(recovered):.2f}%)")
