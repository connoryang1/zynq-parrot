"""Check equal-work packet trials and report whole-pass cycle counts."""
import argparse
import csv
import gzip
from pathlib import Path
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--crossover", action="store_true", help="check the four new binding intervals")
parser.add_argument("logs", type=Path, nargs="+")
args = parser.parse_args()
intervals = (4, 5, 6, 10) if args.crossover else (2, 8, 16)
calls = 60 if args.crossover else 16
packets = calls * 16
interval_list = ",".join(map(str, intervals))
complete = f"width=16 reuse={interval_list} operations={4 * len(intervals) * packets} "
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "calls_per_binding", "packets_per_transport", "ipc_elapsed",
                 "protected_elapsed", "protected_binding_cycles", "protected_percent_saved"))
for path in args.logs:
    read = gzip.open if path.suffix == ".gz" else open
    with read(path, "rt") as source:
        text, marker, exit_status = source.read().partition("RUNNER_EXIT=")
    if not (marker and exit_status.startswith("0\n") and "CORE PASS" in text and "BSG PASS" in text
            and "Test suite passed." in text and "Test suite failed" not in text
            and complete + "checksums=verified payload=verified sequence=verified" in text):
        raise ValueError(f"Missing complete packet workload in {path}")
    rows = [dict(field.split("=", 1) for field in line.split()[1:])
            for line in text.splitlines() if line.startswith("SEL4_NETWORK_BURST ")]
    schedule = [(reuse, slot, mode) for reuse in intervals
                for slot, mode in enumerate(("ipc", "fixed", "fixed", "ipc"))]
    if [(int(r["reuse"]), int(r["slot"]), r["mode"]) for r in rows] != schedule:
        raise ValueError(f"Incorrect pass order in {path}")
    for reuse in intervals:
        elapsed = {"ipc": 0, "fixed": 0}
        binding_cost = 0
        for r in rows:
            if int(r["reuse"]) != reuse:
                continue
            mode = r["mode"]
            samples = [tuple(map(int, v.split(":"))) for v in r["samples"].split(",")]
            if not (int(r["payload"]) == 64 and int(r["width"]) == 16 and int(r["calls"]) == len(samples) == calls
                    and all(len(v) == 6 and min(v) > 0 and v[0] == sum(v[1:]) for v in samples)):
                raise ValueError(f"Incorrect packet or timestamp counts in {path}")
            bind, unbind = int(r["bind_cycles"]), int(r["unbind_cycles"])
            if (int(r["bindings"]) != (calls // reuse if mode == "fixed" else 0)
                    or any((v > 0) != (mode == "fixed") for v in (bind, unbind))):
                raise ValueError(f"Incorrect binding schedule in {path}")
            if int(r["elapsed"]) < bind + unbind + sum(v[0] for v in samples):
                raise ValueError(f"Whole-pass timestamp excludes measured work in {path}")
            binding_cost += bind + unbind
            elapsed[mode] += int(r["elapsed"])
        ipc, fixed = elapsed["ipc"], elapsed["fixed"]
        writer.writerow((path.name.split(".")[0], reuse, 2 * packets, ipc, fixed, binding_cost, round(100*(1-fixed/ipc), 4)))
