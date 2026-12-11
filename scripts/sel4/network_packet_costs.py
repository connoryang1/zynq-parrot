"""Account for steady-state UDP packet savings using each complete FPGA boot."""
import argparse
import csv
from pathlib import Path
import sys

from analyze_network import analyze


def costs(log):
    result = analyze(log, mode="physical-fixed-only")
    for payload in result["payloads"]:
        totals = {}
        for mode in ("ipc", "fixed"):
            slots = [s for s in payload["slots"] if s["mode"] == mode]
            count = sum(s["recurring_sample_count"] for s in slots)
            assert count == 64
            totals[mode] = {k: sum(s["recurring_cycle_sums"][k] for s in slots)
                            for k in ("total", "build", "pre", "stack", "post", "verify")}
        ipc, fixed = totals["ipc"], totals["fixed"]
        saved = {k: ipc[k] - fixed[k] for k in ipc}
        boundary = saved["pre"] + saved["post"]
        assert saved["total"] == saved["build"] + boundary + saved["stack"] + saved["verify"]
        yield (log.name, payload["payload_bytes"], count, ipc["total"], fixed["total"],
               saved["total"], boundary, saved["stack"], saved["build"], saved["verify"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(("log", "payload_bytes", "packets_per_transport", "ipc_cycles",
                     "protected_cycles", "saved_cycles", "saved_enter_and_return_cycles",
                     "saved_handler_cycles", "saved_build_cycles", "saved_verify_cycles"))
    for path in parser.parse_args().logs:
        writer.writerows(costs(path))
