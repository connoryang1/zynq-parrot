"""Compare ordinary round-trip costs on verified hooks-on and hooks-off boots."""
import csv
from pathlib import Path
import re
from statistics import median
import sys

folder = Path(__file__).resolve().parent
board = (folder / "board.log").read_text()
images = {}
for line in (folder / "images.sha256").read_text().splitlines():
    digest, name = line.split()
    images[digest] = Path(name).stem
boots = re.findall(r"^NBF_OK=(ih\d+)\.nbf:([a-f0-9]{64})$", board, re.M)
expected = {(case, n) for case in ("cross-vspace", "same-vspace") for n in (0, 1, 4)}
expected.update({("yield", 0), ("timer-floor", 0)})
results = {}
for boot, digest in boots:
    mode = images[digest]
    if boot in results or f"RUN {boot} rc=0 " not in board:
        raise ValueError(f"missing or repeated board pass for {boot}")
    log, _, verdict = (folder / f"{boot}.log").read_text().partition("RUNNER_EXIT=")
    if not (verdict.startswith("0\n") and "Test suite passed." in log and "Test suite failed." not in log
            and "CORE PASS" in log and "BSG PASS" in log
            and "SEL4_IPCVAL_DONE counters=off stock=see-image-manifest up_local_fence=on asid_reuse=on" in log):
        raise ValueError(f"invalid verdict or guest configuration for {boot}")
    rows = {}
    for line in log.splitlines():
        if line.startswith("SEL4_IPCVAL "):
            fields = dict(item.split("=") for item in line.split()[1:])
            key = fields["case"], int(fields["len"])
            if key in rows or int(fields["samples"]) != 512:
                raise ValueError(f"invalid sample count or duplicate case {boot}/{key}")
            rows[key] = int(fields["median"])
    if rows.keys() != expected or min(rows.values()) <= 0:
        raise ValueError(f"incomplete cases for {boot}")
    results[boot] = mode, rows

writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("case", "words", "hooks_off_cycles", "hooks_on_cycles", "extra_cycles", "extra_percent"))
for key in sorted(expected):
    groups = [[rows[key] for mode, rows in results.values() if mode == want] for want in ("hooks-off", "hooks-on")]
    if [len(g) for g in groups] != [3, 3]:
        raise ValueError("expected three boots per kernel")
    off, on = map(median, groups)
    writer.writerow((*key, off, on, on-off, round(100 * (on/off - 1), 3)))
