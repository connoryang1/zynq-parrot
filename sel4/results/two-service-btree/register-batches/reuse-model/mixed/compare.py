"""Check the work and route taken by all three policies before comparing cycles."""
import csv
import re
import sys
from pathlib import Path

out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("boot", "pass", "ipc_cycles", "protected_cycles", "selective_cycles",
              "percent_saved_vs_ipc", "percent_saved_vs_protected"))
for filename in sys.argv[1:]:
    path = Path(filename)
    text, _, verdict = path.read_text().partition("RUNNER_EXIT=")
    if not (verdict.startswith("0\n") and "Test suite passed." in text and "Test suite failed." not in text
            and "CORE PASS" in text and "BSG PASS" in text):
        raise ValueError(f"{filename}: incomplete or failed run")
    rows = [tuple(map(int, m)) for m in re.findall(
        r"^SHARD_MIX pass=(\d+) mode=(\d+) calls=(\d+) protected=(\d+) bindings=(\d+) cycles=(\d+)$",
        text, re.M)]
    schedule = [(p, m) for p, modes in enumerate(((0, 1, 2), (2, 1, 0))) for m in modes]
    if [(r[0], r[1]) for r in rows] != schedule:
        raise ValueError(f"{filename}: missing or misordered policy")
    for phase in range(2):
        samples = {}
        for p, mode, count, hw_calls, bindings, elapsed in rows:
            if p != phase:
                continue
            if (count, hw_calls, bindings) != [(68, 0, 0), (68, 68, 8), (68, 56, 4)][mode] or elapsed <= 0:
                raise ValueError(f"{filename}: invalid work or route")
            samples[mode] = elapsed
        ipc, hw, selective = (samples[i] for i in range(3))
        out.writerow((path.stem, phase, ipc, hw, selective,
                      round(100*(1-selective/ipc), 3), round(100*(1-selective/hw), 3)))
