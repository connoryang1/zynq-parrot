"""Measure matched direct/process costs using six counterbalanced host trials."""
import argparse
import csv
import itertools
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("build", type=Path)
parser.add_argument("output", type=Path)
args = parser.parse_args()
build = args.build.resolve()
conditions = list(itertools.product(("fine", "narrow", "wide"), ("direct", "process")))
with args.output.open("x") as stream:
    writer = None
    for trial in range(6):
        for position, offset in enumerate((0, 1, 5, 2, 4, 3)):
            profile, path = conditions[(trial + offset) % len(conditions)]
            command = [build / "log-report", build / "prpc-worker", build / "zlib-plugin.so",
                       "8", path, profile]
            lines = subprocess.check_output(command, text=True).splitlines()
            rows = [line.split()[1:] for line in lines if line.startswith("PRPC_APP_NATIVE ")]
            if len(rows) != 3 or lines[-1] != "PASS matched access-log reports":
                raise ValueError(f"Incomplete benchmark: {command}")
            for fields in rows:
                row = dict(trial=trial, position=position, profile=profile)
                row.update(field.split("=", 1) for field in fields)
                if row["path"] != path or row["verified"] != "8" or row["requests"] != "8":
                    raise ValueError(f"Unexpected benchmark result: {row}")
                if writer is None:
                    writer = csv.DictWriter(stream, fieldnames=row.keys())
                    writer.writeheader()
                writer.writerow(row)
