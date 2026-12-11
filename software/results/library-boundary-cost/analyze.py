"""Normalize paired application timings by completed library calls."""
import csv
import gzip
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[1]
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(["application", "profile", "trial", "processing_calls", "direct_run", "ipc_run",
                 "hardware_run", "run_saving_per_call", "lifecycle_delta_outside_run",
                 "lifetime_speedup", "direct_fraction_of_ipc_run",
                 "ipc_gap_recovered", "hardware_over_direct_run"])


def emit(application, profile, trial, calls, run, lifetime):
    direct, ipc, hardware = run
    saved = ipc - hardware
    outside = (lifetime[1] - ipc) - (lifetime[2] - hardware)
    if ipc <= direct:
        raise ValueError(f"no positive IPC processing gap for {application} {profile} trial {trial}")
    writer.writerow([application, profile, trial, calls, *run, round(saved / calls, 2),
                     outside, round(lifetime[1] / lifetime[2], 5), round(direct / ipc, 5),
                     round(saved / (ipc - direct), 5), round(hardware / direct, 5)])


for trial in range(6):
    log = root / f"json-quote/worker-lifetimes/life-32-order{trial}.log.gz"
    with gzip.open(log, "rt") as source:
        rows = [dict(item.split("=") for item in line.split()[1:]) for line in source
                if line.startswith("JSON_QUOTE ")]
    for batch in (1, 16):
        selected = sorted((r for r in rows if int(r["batch"]) == batch), key=lambda r: r["mode"])
        assert [r["mode"] for r in selected] == ["0", "1", "2"]
        calls = 2048 // batch
        assert all(int(r["calls"]) == calls and r["requests"] == "2048" for r in selected)
        assert len({r["digest"] for r in selected}) == 1
        assert int(selected[1]["software"]) == int(selected[2]["hardware"]) == calls + 2
        emit("JSON", batch, trial, calls, [int(r["run"]) for r in selected],
             [int(r["body"]) for r in selected])

with (root / "persistent/sequences.csv").open() as source:
    sequences = [r for r in csv.DictReader(source) if r["requests"] == "8"]
for trial in range(4):
    for size in (65536, 262144, 1048576):
        selected = {r["path"]: r for r in sequences if int(r["trial"]) == trial
                    and r["case"] == f"nasa-jul95-prefix-{size}"}
        paths = [selected[p] for p in ("direct", "ipc-narrow", "hardware")]
        calls = int(paths[1]["calls"]) - 2  # exclude INIT and CLOSE
        assert all(r["verified"] == "8" and int(r["calls"]) == calls + 2 for r in paths)
        assert int(paths[1]["software_calls"]) == int(paths[2]["hardware_calls"]) == calls + 2
        emit("zlib", size, trial, calls, [int(r["run"]) for r in paths],
             [int(r["total_cycles"]) for r in paths])
