"""Count opportunities to fill a 16-packet batch at a single destination."""
import argparse
import csv
import sys
from pathlib import Path

from capture import read_arrivals

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("prefixes", type=Path, nargs="+", help="32 MiB gzip prefixes of MAWI Ethernet pcaps")
args = parser.parse_args()
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("capture", "port", "window_us", "eligible_packets", "enough_followers", "percent"))
for path in args.prefixes:
    start, arrivals = read_arrivals(path)
    for port in (53, 443):
        windows = (10, 100, 1000)
        eligible = 0
        filled = dict.fromkeys(windows, 0)
        for (dest_port, _), times in arrivals.items():
            if dest_port != port:
                continue
            times.sort()
            for i, t in enumerate(times):
                if t >= start + 5_000_000 - max(windows):
                    break
                eligible += 1
                if i + 15 < len(times):
                    delay = times[i + 15] - t
                    for window in windows:
                        filled[window] += delay <= window
        for window in windows:
            out.writerow((path.name, port, window, eligible, filled[window],
                          f"{100 * filled[window] / eligible:.3f}"))
