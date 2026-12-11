"""Check the 64-record worker cost projection against longer FPGA runs."""
import csv
import gzip
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

here = Path(__file__).resolve().parent
checker = here.parents[2] / "applications/json_quote/check_target.py"
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("records", "batch", "rotation", "projected_cycles_saved",
                 "observed_cycles_saved", "processing_cycles_saved",
                 "extra_setup_cycles", "extra_cleanup_cycles", "extra_nonprocessing_cycles"))
reference = {}
with TemporaryDirectory() as temp:
    path = Path(temp) / "guest.log"
    for records in (64, 128, 2048):
        streams = records // 64
        for trial in range(6):
            source = (here.parent / f"public-api-r3/trial-{trial}.log.gz" if streams == 1
                      else here / f"life-{streams}-order{trial}.log.gz")
            with gzip.open(source, "rb") as log:
                path.write_bytes(log.read())
            subprocess.run([sys.executable, str(checker), str(path), "--platform", "fpga",
                            "--trial", str(trial), "--streams", str(streams), "--r3-controls"],
                           stdout=subprocess.DEVNULL, check=True)
            cases = {}
            for line in path.read_text().partition("RUNNER_EXIT=")[0].splitlines():
                if line.startswith("JSON_QUOTE "):
                    row = dict(field.split("=") for field in line.split()[1:])
                    cases[int(row["mode"]), int(row["batch"])] = row
            for batch in (1, 16):
                ipc, rpc = (cases[mode, batch] for mode in (1, 2))
                delta = {k: int(ipc[k]) - int(rpc[k]) for k in ("run", "body", "setup", "cleanup")}
                if records == 64:
                    reference[trial, batch] = delta
                short = reference[trial, batch]
                projection = short["body"] + (streams - 1) * short["run"]
                writer.writerow((records, batch, trial, projection, delta["body"], delta["run"],
                                 -delta["setup"], -delta["cleanup"], delta["run"] - delta["body"]))
