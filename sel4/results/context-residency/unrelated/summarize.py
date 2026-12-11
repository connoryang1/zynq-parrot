"""Report the paired change in elapsed cycles for each population and phase order."""
import argparse
import csv
import gzip
import re
import sys
from pathlib import Path
from statistics import median

routes = (0, 1, 1, 0, 1, 0, 0, 1)
row = re.compile(r"^KV_BACKGROUND phase=(\d+) hardware=(\d+) gets=(\d+) chunks=(\d+) "
                 r"cycles=(\d+) peer_cycles=(\d+)$", re.M)
output = csv.writer(sys.stdout, lineterminator="\n")
parser = argparse.ArgumentParser(description=__doc__)
reports = parser.add_mutually_exclusive_group()
reports.add_argument("--scheduled", action="store_true", help="check the longer guest with no voluntary yields")
reports.add_argument("--peer-progress", action="store_true", help="group scheduled peer intervals by client progress")
reports.add_argument("--peer-milestones", action="store_true", help="measure peer progress from the first work-loop timestamp")
parser.add_argument("logs", nargs="+")
args = parser.parse_args()
scheduled = args.scheduled or args.peer_progress or args.peer_milestones
if args.peer_milestones:
    output.writerow(("run", "phase", "transport", "peer_percent", "elapsed_cycles"))
elif args.peer_progress:
    output.writerow(("run", "transport", "client_stage", "peer_intervals", "sum_cycles", "median_cycles", "max_cycles"))
else:
    units = "total" if scheduled else "cycles"
    output.writerow(("run", "order", "interval", f"ipc_{units}", f"protected_{units}", "pct_change"))
count = 1024 if scheduled else 32
for arg in args.logs:
    path = Path(arg)
    read = gzip.open if path.suffix == ".gz" else open
    with read(path, "rt") as source:
        log, _, exit_code = source.read().partition("RUNNER_EXIT=")
    if not exit_code.startswith("0\n") or not re.search(
            r"Test suite passed\..*CORE PASS.*BSG PASS", log, re.S):
        raise ValueError(f"{arg}: incomplete run")
    samples = [tuple(map(int, fields)) for fields in row.findall(log)]
    if [r[:4] for r in samples] != [(i, hw, count, count) for i, hw in enumerate(routes)]:
        raise ValueError(f"{arg}: incomplete or unexpected phases")
    if not all(0 < r[5] <= r[4] for r in samples):
        raise ValueError(f"{arg}: peer interval is outside the joint interval")
    intervals = [(4, "joint"), (5, "peer")]
    if scheduled:
        marks = [tuple(map(int, fields)) for fields in re.findall(
            r"^KV_PROGRESS phase=(\d+) mark=(\d+) owner=(\d+) peer=(\d+)$", log, re.M)]
        if [(phase, mark) for phase, mark, *_ in marks] != [
                (phase, mark) for phase in range(8) for mark in range(17)]:
            raise ValueError(f"{arg}: incomplete progress samples")
        extended = []
        progress = {}
        for phase, sample in enumerate(samples):
            window = marks[phase * 17:(phase + 1) * 17]
            owner, peer = zip(*[(r[2], r[3]) for r in window])
            if any(a >= b for series in (owner, peer) for a, b in zip(series, series[1:])):
                raise ValueError(f"{arg}: nonmonotonic timestamps")
            events = sorted([(t, 0) for t in owner] + [(t, 1) for t in peer])
            if len({t for t, _ in events}) != len(events):
                raise ValueError(f"{arg}: ambiguous timestamp")
            if events[-1][0] - events[0][0] > sample[4] or peer[-1] - peer[0] > sample[5]:
                raise ValueError(f"{arg}: progress samples outside measured interval")
            if args.peer_milestones:
                origin = min(owner[0], peer[0])
                for mark in (0, 4, 8, 12, 16):
                    output.writerow((path.name.split(".")[0], phase, ("IPC", "protected")[routes[phase]],
                                     mark * 100 // 16, peer[mark] - origin))
            if args.peer_progress:
                for start, end in zip(peer, peer[1:]):
                    if end <= owner[0]:
                        stage = "before"
                    elif start >= owner[-1]:
                        stage = "after"
                    elif owner[0] <= start and end <= owner[-1]:
                        stage = "during"
                    else:
                        stage = "straddling"
                    progress.setdefault((routes[phase], stage), []).append(end - start)
            switches = sum(a[1] != b[1] for a, b in zip(events, events[1:]))
            extended.append((*sample, owner[-1] - owner[0], switches))
        if args.peer_milestones:
            continue
        if args.peer_progress:
            for (route, stage), durations in sorted(progress.items()):
                output.writerow((path.name.split(".")[0], ("IPC", "protected")[route], stage,
                                 len(durations), sum(durations), median(durations), max(durations)))
            continue
        samples = extended
        intervals.extend([(6, "client"), (7, "observed changes between workers")])
    for order, phases in (("IPC first", samples[:4]), ("RPC first", samples[4:]), ("both", samples)):
        for col, interval in intervals:
            ipc, hw = (sum(r[col] for r in phases if r[1] == route) for route in (0, 1))
            output.writerow((path.name.split(".")[0], order, interval, ipc, hw, round(100*(hw/ipc-1), 3)))
