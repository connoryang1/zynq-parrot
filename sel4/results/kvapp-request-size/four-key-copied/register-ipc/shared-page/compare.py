"""Validate paired B+tree runs and report total cycles by request size."""
import argparse
import csv
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
from summarize import read_boot, TOTAL

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--matched-page", action="store_true")
parser.add_argument("--per-size", action="store_true", help="report each request size separately")
parser.add_argument("logs", nargs="+")
args = parser.parse_args()
if args.matched_page:
    paths = ("page-ipc-a", "hybrid-ipc-a", "ordered-page-a", "ordered-page-b",
             "hybrid-ipc-b", "page-ipc-b")
    second = "hybrid_ipc"
    late = "page-late"
else:
    paths = ("mailbox-ipc-a", "chunk4-ipc-a", "ordered-copied-a", "ordered-copied-b",
             "chunk4-ipc-b", "mailbox-ipc-b")
    second = "four_key_ipc"
    late = "copied-chunk4"
writer = csv.writer(sys.stdout, lineterminator="\n")
columns = ["boot", "keys", "shared_page_ipc_cycles", second + "_cycles",
           "protected_cycles", "shared_page_ipc_over_protected"]
if args.matched_page:
    columns.append("hybrid_ipc_over_protected")
if args.per_size:
    columns.extend(["requests", "ordinary_minus_protected_cycles_per_request"])
writer.writerow(columns)
for name in args.logs:
    path = Path(name)
    transcript = path.read_text().partition("RUNNER_EXIT=")[0]
    rows = TOTAL.findall(transcript)
    if (tuple(route for route, _, _ in rows if route in paths) != paths or
            {checksum for _, checksum, _ in rows} != {"0xc847fc939ad9c437"} or
            "Test suite passed." not in transcript or "Test suite failed." in transcript):
        raise ValueError(f"invalid pass order, output or suite verdict in {path}")
    data = read_boot(path, (*paths[1:], late), first_ipc=paths[0])
    groups = [(str(k), [k]) for k in range(1, 9)] if args.per_size else [
        ("all", range(1, 9)), ("1-4", range(1, 5)), ("5-8", range(5, 9))]
    for label, sizes in groups:
        mailbox, ordinary, protected = (sum(data[p][size] for p in pair for size in sizes)
                                       for pair in zip(paths[:3], reversed(paths[3:])))
        row = [path.stem, label, mailbox, ordinary, protected, round(mailbox / protected, 5)]
        if args.matched_page:
            row.append(round(ordinary / protected, 5))
        if args.per_size:
            # read_boot verifies eight requests per size in each of two passes.
            row.extend([16, (ordinary - protected) / 16])
        writer.writerow(row)
