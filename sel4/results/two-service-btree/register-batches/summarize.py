"""Validate one- and four-key calls to two shards and the full balanced FPGA sweep."""
import csv
from pathlib import Path
import re
import sys

row = re.compile(r"SHARD_BATCH pass=(\d+) interval=(\d+) mode=(\d+) batch=(\d+) calls0=(\d+) calls1=(\d+) bindings=(\d+) cycles=(\d+)")
intervals = (4, 8, 16, 32)
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "pass", "interval", "batch", "ipc_cycles", "protected_cycles",
                 "ipc_over_protected"))
for name in sys.argv[1:]:
    path = Path(name)
    text, marker, status = path.read_text().partition("RUNNER_EXIT=")
    if (not marker or not status.startswith("0\n") or "Test suite passed." not in text
            or "Test suite failed." in text or "CORE PASS" not in text or "BSG PASS" not in text):
        raise ValueError(f"invalid suite verdict in {path}")
    expected = [(p, n, m) for p in (0, 1) for n in (intervals if p == 0 else intervals[::-1])
                for m in (range(4) if p == 0 else reversed(range(4)))]
    lines = [line for line in text.splitlines() if line.startswith("SHARD_BATCH")]
    if len(lines) != len(expected):
        raise ValueError(f"incomplete sweep in {path}")
    cycles = {}
    for line, key in zip(lines, expected):
        match = row.fullmatch(line)
        if not match:
            raise ValueError(line)
        p, n, mode, batch, calls0, calls1, bindings, elapsed = map(int, match.groups())
        if ((p, n, mode) != key or elapsed <= 0 or bindings != (64//n if mode % 2 else 0)
                or batch != (1 if mode < 2 else 4) or (calls0, calls1) != (32//batch, 32//batch)):
            raise ValueError(line)
        cycles[key] = elapsed
    for p in (0, 1):
        for n in intervals:
            for batch, mode in ((1, 0), (4, 2)):
                ipc, protected = (cycles[p, n, m] for m in (mode, mode+1))
                writer.writerow((path.stem, p, n, batch, ipc, protected, f"{ipc/protected:.6f}"))
