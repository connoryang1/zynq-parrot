"""Reconcile event-report phase counters with each full worker lifetime."""
import csv
import gzip
import io
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parent
checker = here.parents[3] / "applications/event_report/check_fpga.py"
logs = [Path(arg) for arg in sys.argv[1:]]
validated = subprocess.run([sys.executable, str(checker), "--reports", "8", *map(str, logs)],
                           check=True, capture_output=True, text=True)
runs = list(csv.DictReader(io.StringIO(validated.stdout)))
phases = ("configure", "start", "route", "init", "processing", "close", "release", "destroy", "caller_cleanup")
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("rotation", "position", "mode", "batch", "run_cycles", "lifetime_cycles", *phases))
for rotation, path in enumerate(logs):
    data = gzip.decompress(path.read_bytes()).decode() if path.suffix == ".gz" else path.read_text()
    transcript = data.partition("RUNNER_EXIT=")[0]
    lines = [line for line in transcript.splitlines() if line.startswith("EVENT_PHASE ")]
    if len(lines) != 6:
        raise ValueError(f"missing phase counters in {path}")
    for pos, line in enumerate(lines):
        run = runs[rotation*6 + pos]
        row = dict(item.split("=") for item in line.split()[1:])
        elapsed = [int(row[k]) for k in phases]
        if (set(row) != {"pos", *phases} or int(row["pos"]) != pos or int(run["position"]) != pos
                or sum(elapsed) != int(run["lifetime_cycles"]) or min(elapsed) < 0
                or int(row["processing"]) < int(run["run_cycles"])):
            raise ValueError(f"inconsistent phase timing in {path} at position {pos}")
        out.writerow((rotation, pos, run["mode"], run["batch"], run["run_cycles"], run["lifetime_cycles"], *elapsed))
