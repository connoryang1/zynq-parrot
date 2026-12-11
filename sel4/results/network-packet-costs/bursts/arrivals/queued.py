"""Replay destination queues at measured lwIP service times, with no batching delay."""
import argparse
import csv
import subprocess
import sys
from bisect import bisect_right
from collections import Counter, defaultdict
from pathlib import Path
from statistics import mean, median

from capture import read_arrivals


def batches(times, costs):
    """Yield absolute nanosecond dispatch, completion and arrival times."""
    yield from batches_ns(sorted(t * 1000 for t in times), costs)


def batches_ns(arrivals, costs):
    """Dispatch a sorted nanosecond schedule against service times in nanoseconds."""
    widths = sorted(costs, reverse=True)
    first = 0
    free = 0
    while first < len(arrivals):
        start = max(arrivals[first], free)
        ready = bisect_right(arrivals, start, lo=first) - first
        width = next(w for w in widths if w <= ready)
        free = start + costs[width]
        yield start, free, arrivals[first:first + width]
        first += width


def dispatch(times, costs, cutoff):
    calls = Counter()
    after_window = 0
    for start, _, group in batches(times, costs):
        calls[len(group)] += 1
        if start >= cutoff * 1000:
            after_window += len(group)
    assert sum(w * n for w, n in calls.items()) == len(times)
    return calls, after_window


def service_times(folder):
    logs = sorted(folder.glob("burst?.log"))
    verified = subprocess.check_output([sys.executable, folder / "summarize.py", *logs])
    if len(logs) != 3 or verified != (folder / "cycles.csv").read_bytes():
        raise ValueError("Burst logs disagree with the published measurements")
    boot_means = defaultdict(list)
    for log in logs:
        samples = defaultdict(list)
        for line in log.read_text().partition("RUNNER_EXIT=")[0].splitlines():
            if line.startswith("SEL4_NETWORK_BURST "):
                row = dict(item.split("=") for item in line.split()[1:])
                key = row["mode"], int(row["width"])
                samples[key].extend(int(s.split(":")[0]) for s in row["samples"].split(","))
        for key, cycles in samples.items():
            boot_means[key].append(mean(cycles))
    return {mode: {width: round(80 * median(boot_means[mode, width])) for width in (1, 4, 16)}
            for mode in ("ipc", "fixed")}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefixes", nargs="+", type=Path)
    args = parser.parse_args()
    costs = service_times(Path(__file__).resolve().parents[1])
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("capture", "port", "mode", "packets", "single_calls", "four_calls",
                  "sixteen_calls", "percent_packets_in_sixteens", "packets_dispatched_after_window"))
    for path in args.prefixes:
        start, groups = read_arrivals(path)
        for port in (53, 443):
            for mode, schedule in costs.items():
                calls = Counter()
                after_window = 0
                for (dest_port, _), times in groups.items():
                    if dest_port == port:
                        counts, late = dispatch(times, schedule, start + 5_000_000)
                        calls.update(counts)
                        after_window += late
                n = sum(w * count for w, count in calls.items())
                out.writerow((path.name, port, mode, n, calls[1], calls[4], calls[16],
                              f"{1600 * calls[16] / n:.3f}", after_window))


if __name__ == "__main__":
    main()
