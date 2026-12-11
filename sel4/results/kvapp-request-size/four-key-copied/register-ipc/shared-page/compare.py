"""Validate paired B+tree runs and report total cycles by request size."""
import csv
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
from summarize import read_boot, TOTAL

paths = ("mailbox-ipc-a", "chunk4-ipc-a", "ordered-copied-a", "ordered-copied-b",
         "chunk4-ipc-b", "mailbox-ipc-b")
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "keys", "shared_page_ipc_cycles", "four_key_ipc_cycles",
                 "protected_cycles", "shared_page_ipc_over_protected"))
for name in sys.argv[1:]:
    path = Path(name)
    transcript = path.read_text().partition("RUNNER_EXIT=")[0]
    rows = TOTAL.findall(transcript)
    if (tuple(route for route, _, _ in rows if route in paths) != paths or
            {checksum for _, checksum, _ in rows} != {"0xc847fc939ad9c437"} or
            "Test suite passed." not in transcript or "Test suite failed." in transcript):
        raise ValueError(f"invalid pass order, output or suite verdict in {path}")
    data = read_boot(path, (*paths[1:], "copied-chunk4"), first_ipc=paths[0])
    for label, sizes in (("all", range(1, 9)), ("1-4", range(1, 5)), ("5-8", range(5, 9))):
        mailbox, ordinary, protected = (sum(data[p][size] for p in pair for size in sizes)
                                       for pair in zip(paths[:3], reversed(paths[3:])))
        writer.writerow((path.stem, label, mailbox, ordinary, protected,
                         round(mailbox / protected, 5)))
