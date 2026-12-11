"""Compute packet-weighted latency through synchronous return in the queue replay."""
import argparse
import csv
import sys
from pathlib import Path

from capture import read_arrivals
from queued import batches, service_times


def percentiles(times):
    times.sort()
    return [times[(p * len(times) + 99) // 100 - 1] / 1_000_000 for p in (50, 99)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefixes", nargs="+", type=Path)
    args = parser.parse_args()
    costs = service_times(Path(__file__).resolve().parents[1])
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("capture", "port", "mode", "widths", "packets", "median_ms", "p99_ms"))
    for path in args.prefixes:
        _, groups = read_arrivals(path)
        for port in (53, 443):
            for mode, schedule in costs.items():
                for widths in ((1,), (1, 4, 16)):
                    service = {w: schedule[w] for w in widths}
                    elapsed = []
                    for (dest_port, _), times in groups.items():
                        if dest_port == port:
                            for _, end, arrivals in batches(times, service):
                                elapsed.extend(end - t for t in arrivals)
                    out.writerow((path.name, port, mode, "/".join(map(str, widths)), len(elapsed),
                                  *(f"{value:.6f}" for value in percentiles(elapsed))))


if __name__ == "__main__":
    main()
