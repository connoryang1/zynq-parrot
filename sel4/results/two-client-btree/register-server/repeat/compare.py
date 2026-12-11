"""Check eight verified phases and summarize the two orders separately and together."""
import csv
import re
import sys
from pathlib import Path

pattern = re.compile(r"^KV_TWO_CLIENT phase=(\d+) hardware=(\d+) owner=(\d+) peer=(\d+) cycles=(\d+)$", re.M)
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("boot", "block", "ipc_cycles_per_lookup", "protected_cycles_per_lookup", "throughput_ratio"))
for arg in sys.argv[1:]:
    path = Path(arg)
    log, _, verdict = path.read_text().partition("RUNNER_EXIT=")
    if not (verdict.startswith("0\n") and "CORE PASS" in log and "BSG PASS" in log
            and "Test suite passed." in log and "Test suite failed." not in log):
        raise ValueError(f"{arg}: incomplete run")
    rows = [tuple(map(int, match)) for match in pattern.findall(log)]
    routes = [0, 1, 1, 0, 1, 0, 0, 1]
    if ([r[:4] for r in rows] != [(phase, hw, 32, 32) for phase, hw in enumerate(routes)]
            or any(r[4] <= 0 for r in rows)):
        raise ValueError(f"{arg}: unexpected phases or replies")
    for label, group in (("ipc_first", rows[:4]), ("rpc_first", rows[4:]), ("combined", rows)):
        ipc, rpc = [sum(r[4] for r in group if r[1] == hw) for hw in (0, 1)]
        count = 64 * len(group) // 2
        out.writerow((path.stem, label, ipc/count, rpc/count, round(ipc/rpc, 6)))
