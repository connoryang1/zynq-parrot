"""Check setup and hold slack in the final Vivado build summary."""

import argparse
from decimal import Decimal, InvalidOperation
from pathlib import Path


def check_timing(summary):
    lines = summary.splitlines()
    headers = [i for i, line in enumerate(lines) if line.split()[:1] == ["WNS(ns)"]]
    if len(headers) != 1:
        raise ValueError("expected one timing summary")
    index = headers[0]
    fields = ("WNS(ns)", "TNS(ns)", "TNS Failing Endpoints", "TNS Total Endpoints",
              "WHS(ns)", "THS(ns)", "THS Failing Endpoints", "THS Total Endpoints")
    if not " ".join(lines[index].split()).startswith(" ".join(fields) + " "):
        raise ValueError("unrecognized timing columns")
    if len(lines) <= index + 2:
        raise ValueError("missing timing row")
    row = lines[index + 2].split()
    if len(row) < 8:
        raise ValueError("incomplete timing row")
    setup, hold = Decimal(row[0]), Decimal(row[4])
    if not all(value.is_finite() and value >= 0 for value in (setup, hold)):
        raise ValueError(f"timing failed: setup {setup} ns, hold {hold} ns")
    if any(int(row[col]) != 0 for col in (2, 6)) or any(int(row[col]) <= 0 for col in (3, 7)):
        raise ValueError("timing report has failing endpoints or no measured endpoints")
    return setup, hold


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("summary", type=Path)
    args = parser.parse_args()
    try:
        setup, hold = check_timing(args.summary.read_text())
    except (ValueError, InvalidOperation) as error:
        parser.exit(1, f"{error}\n")
    print(f"Setup slack {setup} ns, hold slack {hold} ns")
