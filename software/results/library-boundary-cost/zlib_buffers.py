"""Compare processing and full worker lifetimes for the two zlib IPC buffer profiles."""
import csv
import json
from pathlib import Path
import sys

root = Path(__file__).resolve().parent.parent / "persistent"
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("trial", "prefix_limit", "narrow_calls", "wide_calls", "wide_run_extra_percent",
                 "wide_lifetime_extra_percent", "fastest_ipc", "hardware_lifetime_saving_percent"))
for trial in range(4):
    records = json.loads((root / f"board-trial{trial}/application.json").read_text())
    for size in (65536, 262144, 1048576):
        selected = [r for r in records if r["case"] == f"nasa-jul95-prefix-{size}"
                    and r["phase"]["requests"] == 8 and r["path"] != "direct"]
        by_path = {r["path"]: r for r in selected}
        if len(selected) != 3 or set(by_path) != {"hardware", "ipc-narrow", "ipc-wide"}:
            raise ValueError("Incomplete transport comparison")
        report = by_path["hardware"]["report"]
        counts = {}
        for path, row in by_path.items():
            phase = row["phase"]
            replies = row["requests"]
            counts[path] = sum(reply["calls"] for reply in replies)
            if (row["trial"] != trial or phase["verified"] != 8
                    or [reply["index"] for reply in replies] != list(range(8))
                    or any(reply["report"] != report for reply in replies)
                    or counts[path] + 2 != phase["calls"]
                    or phase["hardware_calls"] != (phase["calls"] if path == "hardware" else 0)
                    or phase["software_calls"] != (0 if path == "hardware" else phase["calls"])):
                raise ValueError(f"Inconsistent workload in {trial}/{size}/{path}")
        narrow, wide = by_path["ipc-narrow"], by_path["ipc-wide"]
        best = min((narrow, wide), key=lambda row: row["total_cycles"])
        writer.writerow((trial, size, counts["ipc-narrow"], counts["ipc-wide"],
                         round(100 * (wide["phase"]["run"] / narrow["phase"]["run"] - 1), 3),
                         round(100 * (wide["total_cycles"] / narrow["total_cycles"] - 1), 3),
                         best["path"], round(100 * (1 - by_path["hardware"]["total_cycles"]
                                                    / best["total_cycles"]), 3)))
