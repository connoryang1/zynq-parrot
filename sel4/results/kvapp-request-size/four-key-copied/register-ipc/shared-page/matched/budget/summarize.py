"""Validate each staged image and summarize the ordinary and protected request loops."""
import csv
import io
from pathlib import Path
import subprocess
import sys

folder = Path(__file__).resolve().parent
board = (folder / "board.log").read_text()
if "BOARD_SESSION end=" not in board or "BOARD_FAIL" in board:
    raise ValueError("Missing passing board session")
identities = {row["units"]: row for row in csv.DictReader((folder / "images.csv").open())}
if set(identities) != {"0", "255"}:
    raise ValueError("Missing one budget configuration")
for key in ("client", "server"):
    if identities["0"][key] != identities["255"][key]:
        raise ValueError(f"The {key} binary differs across builds")
if identities["0"]["kernel"] == identities["255"]["kernel"]:
    raise ValueError("Kernel builds are identical")
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "budget_units", "budget_cycles", "requests", "ipc_cycles",
                 "protected_cycles", "percent_saved"))
for i, units in enumerate(("0", "255", "255", "0", "0", "255"), 1):
    stem = f"cap{i}"
    if (f"NBF_OK={stem}.nbf:{identities[units]['nbf']}" not in board
            or f"RUN {stem} rc=0 " not in board):
        raise ValueError(f"Wrong or unverified boot for {stem}")
    output = subprocess.check_output([sys.executable, folder.parents[1] / "compare.py",
                                      "--matched-page", folder / (stem + ".log")], text=True)
    rows = list(csv.DictReader(io.StringIO(output)))
    if [r["keys"] for r in rows] != ["all", "1-4", "5-8"]:
        raise ValueError(f"Missing validated request groups for {stem}")
    row = rows[0]
    ipc, protected = int(row["hybrid_ipc_cycles"]), int(row["protected_cycles"])
    writer.writerow((stem, units, int(units) * 256, 128, ipc, protected,
                     round(100 * (ipc - protected) / ipc, 4)))
