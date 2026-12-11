#!/usr/bin/env python3
"""Requalify repeated physical network logs and retain paired operation costs."""
import argparse
import json
from pathlib import Path
import statistics

from analyze_network import analyze


def summarize(logs):
    if len(logs) < 3:
        raise ValueError("at least three physical repetitions are required")
    trials = [analyze(log, mode="physical-fixed-only") for log in logs]
    if len({t["source_sha256"] for t in trials}) != len(trials):
        raise ValueError("duplicate physical transcript")
    payloads = []
    for index, size in enumerate((64, 512, 1400)):
        groups = [trial["payloads"][index] for trial in trials]
        ratios, reductions, batches = [], [], []
        for trial, group in enumerate(groups, 1):
            assert group["payload_bytes"] == size
            ratios.extend(p["recurring_median_speedup"] for p in group["paired_comparisons"])
            reductions.extend(p["recurring_median_reduction_percent"] for p in group["paired_comparisons"])
            for ipc_index, fixed_index in ((0, 1), (3, 2)):
                ipc, fixed = group["slots"][ipc_index], group["slots"][fixed_index]
                hardware_cycles = fixed["total_cycles"] + fixed["bind_cycles"] + fixed["unbind_cycles"]
                batches.append({
                    "trial": trial, "ipc_slot": ipc_index, "fixed_slot": fixed_index,
                    "calls": fixed["calls"],
                    "ipc_all_operations_cycles": ipc["total_cycles"],
                    "fixed_all_operations_cycles": fixed["total_cycles"],
                    "bind_cycles": fixed["bind_cycles"], "unbind_cycles": fixed["unbind_cycles"],
                    "fixed_batch_with_binding_cycles": hardware_cycles,
                    "batch_speedup_with_binding": ipc["total_cycles"] / hardware_cycles,
                    "batch_reduction_percent_with_binding": 100 * (1 - hardware_cycles / ipc["total_cycles"]),
                })
        accounting = {}
        for mode in ("ipc", "fixed"):
            slots = [slot for group in groups for slot in group["slots"] if slot["mode"] == mode]
            sums = {name: sum(slot["recurring_cycle_sums"][name] for slot in slots)
                    for name in slots[0]["recurring_cycle_sums"]}
            count = sum(slot["recurring_sample_count"] for slot in slots)
            boundary = sums["pre"] + sums["post"]
            accounting[mode] = {
                "operations": count, "cycle_sums": sums,
                "mean_boundary_cycles": boundary / count,
                "boundary_percent_of_operation_cycles": 100 * boundary / sums["total"],
                "mean_operation_cycles": sums["total"] / count,
            }
        batch_ratios = [b["batch_speedup_with_binding"] for b in batches]
        payloads.append({
            "payload_bytes": size,
            "paired_recurring_speedup_median": statistics.median(ratios),
            "paired_recurring_speedup_range": [min(ratios), max(ratios)],
            "paired_recurring_reduction_percent_median": statistics.median(reductions),
            "paired_recurring_reduction_percent_range": [min(reductions), max(reductions)],
            "batch_speedup_with_binding_median": statistics.median(batch_ratios),
            "batch_speedup_with_binding_range": [min(batch_ratios), max(batch_ratios)],
            "batches_with_binding": batches,
            "recurring_cycle_accounting": accounting,
            "first_samples_by_trial": [{mode: g["mode_summaries"][mode]["bootstrap_samples_cycles"]
                                        for mode in ("ipc", "fixed")} for g in groups],
        })
    return {
        "scope": "physical seL4 complete in-memory IPv4/UDP echo operations using the accepted fixed-entry hardware",
        "trial_count": len(trials), "operation_count": sum(t["raw_sample_count"] for t in trials),
        "recurring_operation_count": sum(t["recurring_sample_count"] for t in trials),
        "sources": [{"file": str(log), "sha256": trial["source_sha256"]} for log, trial in zip(logs, trials)],
        "setup_cleanup_by_trial": [t["lifecycle"] for t in trials], "payloads": payloads,
        "interpretation": [
            "Operation intervals include packet construction, complete RPC/stack work, and independent reply verification.",
            "Recurring ratios pair slot0/1 and slot3/2; every bootstrap is retained separately.",
            "Batch ratios include every first/recurring operation plus hardware binding and unbinding; they exclude process/stack setup and cleanup.",
            "Setup/cleanup are measured for one shared comparison process; separate per-route process lifetimes were not measured.",
            "NIC, Ethernet, wire, socket blocking and driver scheduling are excluded.",
            "No retained-thread performance or equal CPU accounting is established by this fixed-entry control.",
        ],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    args = parser.parse_args()
    try:
        result = summarize(args.logs)
    except (OSError, ValueError) as error:
        parser.exit(1, "INVALID NETWORK REPETITIONS: " + str(error) + "\n")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
