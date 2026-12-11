"""Compare stock and ASID-reuse service sweeps on one physical bitstream."""
import argparse
import csv
import re
import sys
from pathlib import Path

workloads = ("null", "kv-get", "btree-get", "compute16", "compute64", "compute256",
             "compute1024", "compute4096")
paths = ("in-process", "software", "hardware", "hardware-raw-early-meta", "lean-final")
distribution = re.compile(r"SEL4_RPC_DISTRIBUTION path=sweep/(\S+)/(\S+) samples=(\d+) "
                          r"min=(\d+) median=(\d+) p95=(\d+) max=(\d+)")
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("session", type=Path)
parser.add_argument("--bit-sha256", required=True)
args = parser.parse_args()
board = (args.session / "board.log").read_text()
bits = re.findall(r"^LOADING_BIT_SHA256=([0-9a-f]{64})$", board, re.M)
if not bits or set(bits) != {args.bit_sha256} or "BOARD_SESSION end=" not in board:
    raise ValueError("expected completed session with specified overlay")
data = {}
for variant, image in (("stock","ipcval-rpcbt"), ("reuse","ipcval-asidfix")):
    if not re.search(rf"^RUN {image} rc=0 markers=[1-9]\d*$", board, re.M):
        raise ValueError(f"unsuccessful board runner for {image}")
    log = (args.session / f"{image}.log").read_text(errors="replace")
    for verdict in ("Test suite passed. 3 tests passed.", "CORE PASS", "BSG PASS"):
        if verdict not in log:
            raise ValueError(f"{image} missing {verdict}")
    if re.search(r"CORE FAIL|BSG FAIL|Test suite failed|timeout reached", log, re.I):
        raise ValueError(f"{image} contains failing verdict")
    for name in workloads:
        for path in paths:
            # The foreground runner can echo its saved transcript. Allow only
            # identical duplicates and keep them as one distribution.
            samples = {tuple(map(int, m.groups()[2:])) for m in distribution.finditer(log)
                       if m.group(1) == name and m.group(2) == path}
            if len(samples) != 1:
                raise ValueError(f"ambiguous or missing {image}/{name}/{path}")
            (count, lo, med, tail, hi), = samples
            if count != 64 or not 0 < lo <= med <= tail <= hi:
                raise ValueError(f"invalid distribution {image}/{name}/{path}")
            if path in ("lean-final","hardware-raw-early-meta"):
                failures = set(re.findall(rf"SEL4_RPC_SWEEP_FAILURES path={path} workload={name} failed=(\d+)", log))
                if failures != {"0"}:
                    raise ValueError(f"missing or failed checks for {image}/{name}/{path}")
            data[variant, name, path] = med
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(["kernel","workload",*paths,"ipc_over_lean"])
for variant in ("stock","reuse"):
    for name in workloads:
        times = [data[variant, name, path] for path in paths]
        writer.writerow([variant, name, *times, f"{times[1]/times[-1]:.3f}"])
