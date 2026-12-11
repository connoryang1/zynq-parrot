"""Validate the completed guest and report packet cycles for each matched burst width."""
import csv
from pathlib import Path
import re
import sys

record = re.compile(
    r"SEL4_NETWORK_BURST payload=64 width=(\d+) slot=(\d+) mode=(\w+) calls=(\d+) "
    r"bind_cycles=(\d+) unbind_cycles=(\d+) samples=([\d,:]+)")
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "packets_per_call", "packets_per_transport", "ipc_cycles",
                 "protected_cycles", "ipc_cycles_per_packet", "protected_cycles_per_packet",
                 "protected_percent_saved"))
for filename in sys.argv[1:]:
    path = Path(filename)
    text, mark, status = path.read_text().partition("RUNNER_EXIT=")
    if not (mark and status.startswith("0\n") and "CORE PASS" in text and "BSG PASS" in text
            and "Test suite passed." in text and "Test suite failed" not in text
            and "widths=1,4,16 operations=384 checksums=verified payload=verified sequence=verified" in text):
        raise ValueError(f"Incomplete guest in {path}")
    rows = record.findall(text)
    schedule = [(w, s, m) for w in (1, 4, 16) for s, m in enumerate(("ipc", "fixed", "fixed", "ipc"))]
    if [(int(w), int(s), m) for w, s, m, *_ in rows] != schedule:
        raise ValueError(f"Unexpected transport order in {path}")
    for width in (1, 4, 16):
        cycles = {"ipc": 0, "fixed": 0}
        for w, _, mode, calls, bind, unbind, samples in rows:
            if int(w) != width:
                continue
            values = [tuple(map(int, sample.split(":"))) for sample in samples.split(",")]
            if len(values) != int(calls) or len(values) * width != 32:
                raise ValueError(f"Incorrect number of packets in {path}")
            if any(len(v) != 6 or min(v) <= 0 or sum(v[1:]) != v[0] for v in values):
                raise ValueError(f"Inconsistent timestamps in {path}")
            if any((int(v) > 0) != (mode == "fixed") for v in (bind, unbind)):
                raise ValueError(f"Unexpected binding costs in {path}")
            cycles[mode] += int(bind) + int(unbind) + sum(v[0] for v in values)
        ordinary, protected = cycles["ipc"], cycles["fixed"]
        writer.writerow((path.stem, width, 64, ordinary, protected, ordinary / 64,
                         protected / 64, round(100 * (1 - protected / ordinary), 4)))
