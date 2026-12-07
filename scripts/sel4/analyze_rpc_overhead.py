#!/usr/bin/env python3
"""Derive whole-service and component costs from a qualified FPGA transcript."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess


def analyze(log, *, scheduling=False):
    checker = Path(__file__).with_name("check_blackparrot_rpc_result.sh")
    checker_args = [str(checker), "--physical", "--shared-buffer",
                    "--components", "--lifecycle", "--caller-badge", "24090"]
    if scheduling:
        checker_args.append("--scheduling")
    subprocess.run([*checker_args, str(log)], check=True,
                   capture_output=True, text=True)
    data = log.read_bytes()
    lines = data.decode().replace("\r", "").splitlines()
    totals, components = {}, {}
    for line in lines:
        if line.startswith("SEL4_RPC_DISTRIBUTION "):
            row = dict(re.findall(r"(\w+)=([^ ]+)", line))
            totals[row["path"]] = int(row["median"])
        elif line.startswith("SEL4_RPC_COMPONENTS "):
            row = dict(re.findall(r"(\w+)=([^ ]+)", line))
            components[row["path"]] = {
                name: int(row[name + "_median"])
                for name in ("pre", "service", "post")
            }
    wrappers = {path: row["pre"] + row["post"]
                for path, row in components.items()}
    premiums = {path: value - wrappers["in-process"]
                for path, value in wrappers.items()}
    return {
        "source": log.name,
        "source_sha256": hashlib.sha256(data).hexdigest(),
        "scope": "PYNQ-Z2 complete bounded-search service",
        "warm_total_median_cycles": {
            p: totals[p] for p in components
        },
        "warm_component_median_cycles": components,
        "pre_plus_post_component_medians_cycles": wrappers,
        "transport_premium_over_direct_component_medians_cycles": premiums,
        "hardware_transport_premium_removed_percent": round(
            100 * (1 - premiums["hardware"] / premiums["software"]), 3),
        "complete_service_software_over_hardware_ratios": {
            state.rstrip("/") or "warm": round(totals[state + "software"]
                                     / totals[state + "hardware"], 4)
            for state in ("", "l1d-cold/", "data-hierarchy-cold/")
        },
        "warm_hardware_over_direct_total_ratio": round(
            totals["hardware"] / totals["in-process"], 4),
        "warm_software_over_direct_total_ratio": round(
            totals["software"] / totals["in-process"], 4),
        "interpretation": [
            "Component arrays are independently sorted; do not add medians into a total.",
            "Direct total is a matched reference, not a measured optimized RPC result.",
            "Hardware wrapper costs include software validation and hardware transitions; "
            "these samples do not isolate instructions inside each wrapper.",
            "Fallback is a correctness control and is excluded from the IPC baseline.",
        ],
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--scheduling", action="store_true",
                        help="require the candidate's scheduling regression marker")
    args = parser.parse_args()
    print(json.dumps(analyze(args.log, scheduling=args.scheduling), indent=2))
