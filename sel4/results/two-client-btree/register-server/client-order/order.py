"""Report the observed order of client lookups from the FPGA cycle counter."""
import csv
import re
import sys
from itertools import groupby
from pathlib import Path

row = re.compile(r"KV_ORDER phase=(\d+) client=(\d+) index=(\d+) start=(\d+)")
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("boot", "phase", "transport", "successive_pairs", "changed_client", "longest_run"))
for name in sys.argv[1:]:
    path = Path(name)
    log, _, verdict = path.read_text().partition("RUNNER_EXIT=")
    if not (verdict.startswith("0\n") and "CORE PASS" in log and "BSG PASS" in log
            and "Test suite passed." in log and "Test suite failed." not in log):
        raise ValueError(f"{name}: missing successful guest or runner verdict")
    totals = re.findall(r"^KV_TWO_CLIENT phase=(\d+) hardware=(\d+) owner=(\d+) peer=(\d+) cycles=\d+$",
                        log, re.MULTILINE)
    expected = [(str(p), str(int(p in (1, 2))), "32", "32") for p in range(4)]
    if totals != expected:
        raise ValueError(f"{name}: missing phases or unverified replies")
    samples = {}
    for line in log.splitlines():
        if line.startswith("KV_ORDER"):
            match = row.fullmatch(line)
            if match is None:
                raise ValueError(f"{name}: malformed event {line}")
            phase, client, index, start = map(int, match.groups())
            key = phase, client, index
            if key in samples:
                raise ValueError(f"{name}: repeated {key}")
            samples[key] = start
    if len(samples) != 256:
        raise ValueError(f"{name}: expected 256 distinct lookup starts")
    last = -1
    for phase in range(4):
        events = []
        for client in range(2):
            times = [samples[phase, client, i] for i in range(32)]
            if any(a >= b for a, b in zip(times, times[1:])):
                raise ValueError(f"{name}: out-of-order samples for client {client}")
            events.extend((t, client) for t in times)
        events.sort()
        times, clients = zip(*events)
        if times[0] <= last or len(set(times)) != 64:
            raise ValueError(f"{name}: ambiguous event order in phase {phase}")
        last = times[-1]
        runs = [sum(1 for _ in run) for _, run in groupby(clients)]
        out.writerow((path.stem, phase, "rpc" if phase in (1, 2) else "ipc",
                      len(clients) - 1, len(runs) - 1, max(runs)))
