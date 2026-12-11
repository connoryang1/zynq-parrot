"""Validate the three FPGA runs and summarize equal-work cycle counts."""
import gzip
import re
import sys
from pathlib import Path
from statistics import mean, median

directory = Path(sys.argv[1])
expected = [(peer, stride) for stride in (1, 8, 64) for peer in (1, 2, 2, 1)]
by_stride = {stride: [] for stride in (1, 8, 64)}
for boot in range(1, 4):
    path = directory / f"stream{boot}.log"
    if path.exists():
        log = path.read_text()
    else:
        with gzip.open(str(path) + ".gz", "rt") as src:
            log = src.read()
    if re.search(r"CORE(?:\[0\])? FAIL|BSG FAIL|DIGEST_OR_CONTEXT_FAILED", log):
        raise ValueError(f"{path}: failure")
    verdict = re.search(r"RESIDENCY_DONE\s+.*?CORE(?:\[0\])? PASS.*?BSG PASS", log, re.S)
    if not verdict:
        raise ValueError(f"{path}: missing target or host verdict")
    rows = [tuple(int(value, 16) for value in row) for row in
            re.findall(r"^(?:AB)?STREAM (0x[\da-fA-F]+) (0x[\da-fA-F]+) (0x[\da-fA-F]+)\s*$",
                       log[:verdict.start()], re.M)]
    if [(peer, stride) for peer, stride, cycles in rows] != expected:
        raise ValueError(f"{path}: unexpected trials {rows}")
    for stride in by_stride:
        resident, shared = (mean(c for p, s, c in rows if p == peer and s == stride)
                            for peer in (1, 2))
        by_stride[stride].append((resident, shared, 100 * (shared / resident - 1)))
print("steps/handoff | resident cycles | shared-bank cycles | extra time (median, range)")
for stride, runs in by_stride.items():
    resident, shared, percent = zip(*runs)
    print(f"{stride:13} | {median(resident):15,.1f} | {median(shared):18,.1f} | "
          f"{median(percent):.2f}% ({min(percent):.2f}–{max(percent):.2f}%)")
