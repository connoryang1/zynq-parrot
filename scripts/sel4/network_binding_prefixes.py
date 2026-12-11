"""Compare cumulative packet costs over each measured prefix of a binding."""
import argparse
import csv
from itertools import accumulate
from pathlib import Path
import sys

from analyze_network import PAYLOADS, analyze, parse_rows


def paired_prefixes(log):
    mode = "physical-fixed-only"
    analyze(log, mode=mode)  # Require guest, core and host completion.
    rows, _ = parse_rows(log.read_text(), mode=mode)
    for payload in PAYLOADS:
        group = [row for row in rows if row["payload_bytes"] == payload]
        for ipc_slot, fixed_slot in ((0, 1), (3, 2)):
            ipc, fixed = group[ipc_slot], group[fixed_slot]
            overhead = fixed["bind_cycles"] + fixed["unbind_cycles"]
            savings = accumulate(a["total"] - b["total"]
                                 for a, b in zip(ipc["samples"], fixed["samples"]))
            for calls, saved in enumerate(savings, start=1):
                yield log.name, payload, ipc_slot, fixed_slot, calls, overhead, saved - overhead


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(("log", "payload_bytes", "ipc_slot", "fixed_slot", "calls",
                     "bind_plus_unbind_cycles", "net_cycles_saved"))
    for log in parser.parse_args().logs:
        writer.writerows(paired_prefixes(log))
