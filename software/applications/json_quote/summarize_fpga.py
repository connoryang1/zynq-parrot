"""Report paired FPGA timings after all six independently validated rotations."""
import argparse
from pathlib import Path
from statistics import median
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("logs", nargs=6, type=Path, help="full board logs, trial 0 through 5")
parser.add_argument("--r3-controls", action="store_true")
parser.add_argument("--streams", type=int, choices=(1, 2, 32), default=1)
parser.add_argument("--offline-batches", action="store_true")
args = parser.parse_args()
record_count = 64 * args.streams
here = Path(__file__).parent
cases = {}
for trial, log in enumerate(args.logs):
    command = [sys.executable, str(here / "check_target.py"), str(log),
               "--platform", "fpga", "--trial", str(trial), "--streams", str(args.streams)]
    if args.r3_controls:
        command.append("--r3-controls")
    if args.offline_batches:
        command.append("--offline-batches")
    subprocess.run(command, check=True)
    for line in log.read_text(errors="replace").split("RUNNER_EXIT=", 1)[0].splitlines():
        if not line.startswith("JSON_QUOTE "):
            continue
        row = {k: int(v) for k, v in (item.split("=") for item in line.split()[1:])}
        cases[trial, row["mode"], row["batch"]] = row

for batch in ((16, 64) if args.offline_batches else (1, 16)):
    print(f"\nBatch {batch}, cycles per verified record. Ratios are paired by rotation.")
    for field in ("run", "body"):
        costs = [[cases[i, mode, batch][field] / record_count for i in range(6)] for mode in range(3)]
        speedups = [ipc / hw for ipc, hw in zip(costs[1], costs[2])]
        premiums = [100 * (hw / direct - 1) for direct, hw in zip(costs[0], costs[2])]
        print(f"{field} direct={median(costs[0]):.1f} IPC={median(costs[1]):.1f} "
              f"hardware={median(costs[2]):.1f}, IPC/hardware {median(speedups):.3f}x "
              f"[{min(speedups):.3f}, {max(speedups):.3f}], hardware/direct premium "
              f"{median(premiums):.1f}% [{min(premiums):.1f}, {max(premiums):.1f}]")

if args.offline_batches:
    print("\nLifetime speedup from batching 64 instead of 16 offline records:")
    for mode, label in enumerate(("direct", "ordinary IPC", "hardware")):
        ratios = [cases[i, mode, 16]["body"] / cases[i, mode, 64]["body"] for i in range(6)]
        print(f"{label}: {median(ratios):.3f}x [{min(ratios):.3f}, {max(ratios):.3f}]")
