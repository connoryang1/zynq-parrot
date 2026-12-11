"""Compare one-call and four-call BLAKE2s transactions for identical message/digest pairs."""
import csv
import json
from pathlib import Path
import sys

from check_library_target import check

root = Path(__file__).resolve().parents[1]
results = root / "software/results"
cases = {r["name"]: r for r in json.loads((results / "library-fixtures.json").read_text())["cases"]}
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("trial", "bytes", "path", "four_call_cycles", "one_call_cycles",
                 "cycles_saved", "percent_saved"))
for trial in range(3):
    path = results / f"alignment/fpga/blake2-trial{trial}-raw.log"
    rows = {(r["case"], r["path"]): r for r in check(path, "blake2", physical=True)["rows"]}
    for size in (64, 512, 3072):
        one = f"blake2/one-shot-{size}"
        four = f"blake2/stream-{size}"
        for field in ("input_sha256", "expected_sha256", "input_bytes", "output_bytes"):
            if cases[one][field] != cases[four][field]:
                raise ValueError(f"Unmatched {field} for {size} bytes")
        for mode in ("function", "runtime-direct", "mailbox"):
            single, stream = rows[one, mode], rows[four, mode]
            if (single["calls"], stream["calls"]) != (1, 4):
                raise ValueError(f"Unexpected call count for {path.name} {mode}")
            saved = stream["median"] - single["median"]
            writer.writerow((trial, size, mode, stream["median"], single["median"],
                             saved, round(100 * saved / stream["median"], 3)))
