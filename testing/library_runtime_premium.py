"""Compare bare-metal handler, in-domain runtime and protected mailbox costs."""
import csv
from pathlib import Path
import sys

from check_library_target import check

root = Path(__file__).resolve().parents[1]
logs = root / "software/results/alignment/fpga"
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("library", "case", "trial", "handler", "direct_runtime", "protected_mailbox",
                 "direct_minus_handler", "protected_minus_direct", "direct_share_percent"))
for library in ("json", "lz4", "blake2", "zlib"):
    for trial in range(3):
        cases = {}
        for row in check(logs / f"{library}-trial{trial}-raw.log", library, physical=True)["rows"]:
            cases.setdefault(row["case"], {})[row["path"]] = row["median"]
        for name, modes in cases.items():
            handler, direct, protected = (modes[k] for k in ("function", "runtime-direct", "mailbox"))
            total_extra = protected - handler
            writer.writerow((library, name, trial, handler, direct, protected,
                             direct - handler, protected - direct,
                             round(100 * (direct - handler) / total_extra, 3)))
