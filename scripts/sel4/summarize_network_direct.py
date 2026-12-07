#!/usr/bin/env python3
"""Requalify physical repetitions and summarize protected overhead over direct."""
import argparse
import json
from pathlib import Path
import statistics

from analyze_network_direct import analyze


def distribution(values):
    return {"median": statistics.median(values), "range": [min(values), max(values)]}


def aggregate_pairs(pairs):
    return {
        "paired_comparison_count": len(pairs),
        "direct_recurring_median_cycles": distribution([p["direct_recurring_median_cycles"] for p in pairs]),
        "candidate_recurring_median_cycles": distribution([p["candidate_recurring_median_cycles"] for p in pairs]),
        "candidate_over_direct_recurring_cost_ratio": distribution([p["candidate_over_direct_recurring_cost_ratio"] for p in pairs]),
        "recurring_excess_cycles": distribution([p["recurring_excess_cycles"] for p in pairs]),
        "recurring_overhead_percent": distribution([p["recurring_overhead_percent"] for p in pairs]),
        "batch_all_33_including_binding": {
            "candidate_over_direct_cost_ratio": distribution([
                p["batch_all_operations_including_binding"]["candidate_over_direct_cost_ratio"] for p in pairs]),
            "excess_cycles": distribution([
                p["batch_all_operations_including_binding"]["excess_cycles"] for p in pairs]),
            "overhead_percent": distribution([
                p["batch_all_operations_including_binding"]["overhead_percent"] for p in pairs]),
        },
        "raw_pairs": pairs,
    }


def summarize(logs):
    if len(logs) < 3:
        raise ValueError("at least three physical repetitions are required")
    trials = [analyze(log, mode="physical") for log in logs]
    if len({trial["source_sha256"] for trial in trials}) != len(trials):
        raise ValueError("duplicate physical transcript")
    payloads = []
    for index, size in enumerate((64, 512, 1400)):
        groups = [trial["payloads"][index] for trial in trials]
        assert all(group["payload_bytes"] == size for group in groups)
        hardware = [{"trial": index + 1, **pair} for index, group in enumerate(groups)
                    for pair in group["primary_hardware_vs_direct"]]
        ipc = [{"trial": index + 1, **pair} for index, group in enumerate(groups)
               for pair in group["secondary_ipc_vs_direct"]]
        payloads.append({
            "payload_bytes": size,
            "primary_hardware_protected_over_direct": aggregate_pairs(hardware),
            "secondary_ipc_over_direct": aggregate_pairs(ipc),
            "bootstrap_samples_by_trial": [{mode: group["mode_summaries"][mode]["bootstrap_samples_cycles"]
                                            for mode in ("direct", "fixed", "ipc")} for group in groups],
        })
    return {
        "scope": "BP-SEL4-004 physical protected execution overhead relative to equivalent direct in-process lwIP UDP operations",
        "trial_count": len(trials), "operations": sum(trial["operations"] for trial in trials),
        "direct_operations": sum(trial["direct_operations"] for trial in trials),
        "server_operations": sum(trial["server_operations"] for trial in trials),
        "recurring_operations": sum(trial["recurring_sample_count"] for trial in trials),
        "sources": [{"file": str(log), "sha256": trial["source_sha256"]} for log, trial in zip(logs, trials)],
        "lifecycle_by_trial": [trial["lifecycle"] for trial in trials], "payloads": payloads,
        "interpretation": [
            "Primary hardware/direct cost ratios above one are overhead; signed excess and percentages are retained without clamping.",
            "Recurring figures summarize adjacent phase-median comparisons across qualified repetitions; ranges are min/max, not confidence intervals.",
            "Both once-initialized stack instances process 396 packets per trial; paired phases match preceding packet count, input bytes and IP-ID state.",
            "Packet construction, execution and independent verification are charged; direct pays no RPC encoding, validation or dispatch.",
            "Every first sample is retained separately. The 33-operation batch figures include all first calls and actual hardware BIND/UNBIND.",
            "Stack initialization/close and comparison process/stack setup/cleanup remain separate; server initialization is contained within comparison setup.",
            "There is no total isolated application-lifetime estimate; NIC, Ethernet, wire and blocking-driver behavior are unmeasured.",
            "Process, address-space and cache effects are part of observed path costs; differences do not isolate transition hardware alone.",
            "This uses accepted fixed-entry hardware and establishes no additional retained-thread performance or CPU-accounting equivalence.",
        ],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    args = parser.parse_args()
    try:
        result = summarize(args.logs)
    except (OSError, ValueError) as error:
        parser.exit(1, "INVALID DIRECT-REFERENCE REPETITIONS: " + str(error) + "\n")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
