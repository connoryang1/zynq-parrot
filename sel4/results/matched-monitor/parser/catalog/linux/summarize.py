"""Summarize six timed reports per path per invocation, weighting boots equally."""
import argparse
import gzip
from pathlib import Path
import re
from statistics import median


def read_run(path):
    opener = gzip.open if path.suffix == ".gz" else open
    with opener(path, "rt") as stream:
        text = stream.read().replace("\r", "")
    rows = re.findall(r"^LINUX_CATALOG trial=(\d+) records=64 unit=(cycles|ns) "
                      r"direct=(\d+) socket=(\d+) futex=(\d+)$", text, re.M)
    if [int(row[0]) for row in rows] != list(range(6)) or len({r[1] for r in rows}) != 1:
        raise ValueError(f"{path}: expected six ordered trials in the same units")
    if not re.search(r"^LINUX_CATALOG_PASS$", text, re.M):
        raise ValueError(f"{path}: missing guest completion")
    unit = rows[0][1]
    if unit == "cycles" and not all(m in text for m in
            ("Linux version 6.6.0", "1 node, 1 CPU", "FGBG_CASE_EXIT 0 rc=0", "BSG PASS",
             "BITSTREAM_SHA256=4aa9b7981589060eddddd356421e6ac8d1ba84baa75167c7e75ad67ac02b657a",
             "NBF_SHA256=7b8a1c461667b4dc770f62373f6362d4816e226e1f10b3cdf05638e413a5889b",
             "0d900f64469296fb3a66c564ac5ae2a4f6b7d98032eb5683dbb5fdc3dd7204f9  /tmp/fgbg")):
        raise ValueError(f"{path}: incomplete Linux FPGA run")
    samples = [[int(x)/64 for x in row[2:]] for row in rows]
    if min(min(row) for row in samples) <= 0:
        raise ValueError(f"{path}: expected positive elapsed times")
    per_run = [median(col) for col in zip(*samples)]
    per_run.extend(median(row[i]-row[0] for row in samples) for i in (1, 2))
    return unit, per_run


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("transcripts", type=Path, nargs="+")
    args = parser.parse_args()
    runs = [read_run(p) for p in args.transcripts]
    if len({u for u, _ in runs}) != 1 or len(set(p.resolve() for p in args.transcripts)) != len(runs):
        parser.error("supply distinct runs with the same units")
    routes = ("direct", "socket", "futex", "socket minus direct", "futex minus direct")
    print("metric,unit,boots_or_invocations,min_per_record,median_per_record,max_per_record")
    for route, values in zip(routes, zip(*(v for _, v in runs))):
        print(f"{route},{runs[0][0]},{len(values)},{min(values):.2f},{median(values):.2f},{max(values):.2f}")
