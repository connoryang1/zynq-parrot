#!/usr/bin/env python3
"""Validate equivalent direct/IPC/hardware in-memory lwIP UDP operations.

The primary comparison measures hardware cost relative to direct execution.
First samples, full batches, and lifecycle costs are retained independently.
"""

import argparse
from functools import lru_cache
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import statistics
import sys


ROOT = Path(__file__).resolve().parents[2]
PAYLOADS = (64, 512, 1400)
PHYSICAL_MODES = ("direct", "ipc", "direct", "fixed", "fixed", "direct", "ipc", "direct")
QEMU_MODES = ("direct", "ipc", "ipc", "direct")
COMPONENTS = ("total", "build", "pre", "stack", "post", "verify")
UINT64_MAX = (1 << 64) - 1
SUITE_PASS = "Test suite passed. 3 tests passed. 0 tests disabled."
TEST_PASS = "Test SEL4NETWORKDIRECT0001 passed"
COMPLETE = (
    r"SEL4_NETWORK_DIRECT_COMPLETE stack=lwip-2\.2\.1 protocol=ipv4-udp-echo "
    r"interface=memory payloads=64,512,1400 operations=([0-9]+) "
    r"direct_operations=([0-9]+) server_operations=([0-9]+) "
    r"checksums=verified payload=verified input=matched "
    r"first=retained lifecycle=separate setup_cycles=([0-9]+)")
LIFECYCLE = (
    r"SEL4_NETWORK_DIRECT_LIFECYCLE direct_init_cycles=([0-9]+) "
    r"direct_close_cycles=([0-9]+) server_init_cycles=([0-9]+) "
    r"server_close_cycles=([0-9]+)")


@lru_cache(maxsize=1)
def simulator_checker():
    spec = importlib.util.spec_from_file_location(
        "network_direct_check_run", ROOT / "testing/check_run.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def positive(value, field):
    value = int(value)
    if not 0 < value <= UINT64_MAX:
        raise ValueError(field + " must be a positive uint64")
    return value


def one_marker(lines, prefix, expression):
    candidates = [(i, line) for i, line in enumerate(lines) if prefix in line]
    if len(candidates) != 1:
        raise ValueError("expected exactly one " + prefix)
    index, line = candidates[0]
    match = re.fullmatch(expression, line)
    if match is None:
        raise ValueError("malformed marker: " + prefix)
    return index, match


def reject_failures(text):
    checker = simulator_checker()
    if checker.FAIL.search(text) or checker.TIMEOUT.search(text) or checker.ERROR.search(text) or re.search(
            r"\*\*\* FAILURES DETECTED \*\*\*|\bTest\s+\S+\s+failed\b"
            r"|\bTest suite failed\b", text, re.I):
        raise ValueError("failure, timeout, error, or assertion in transcript")


def parse_rows(text, *, mode="physical"):
    """Parse only the timing contract; analyze also qualifies all verdicts."""
    if mode not in ("physical", "qemu"):
        raise ValueError("unknown evidence mode")
    modes = PHYSICAL_MODES if mode == "physical" else QEMU_MODES
    lines = text.splitlines()
    if any("BP_NETWORK_" in line or "SEL4_NETWORK_RAW" in line
           or "SEL4_NETWORK_COMPLETE" in line for line in lines):
        raise ValueError("mixed old-network or standalone evidence")
    candidates = [line for line in lines if "SEL4_NETWORK_DIRECT_RAW" in line]
    if len(candidates) != len(PAYLOADS) * len(modes):
        raise ValueError("unexpected number of timing rows")
    expression = (r"SEL4_NETWORK_DIRECT_RAW payload=([0-9]+) slot=([0-9]+) "
                  r"mode=(direct|ipc|fixed) calls=([0-9]+) "
                  r"bind_cycles=([0-9]+) unbind_cycles=([0-9]+) samples=([0-9:,]+)")
    rows = []
    for ordinal, line in enumerate(candidates):
        match = re.fullmatch(expression, line)
        if match is None:
            raise ValueError("malformed timing row")
        payload, slot, name, calls, bind, unbind, sample_text = match.groups()
        payload, slot, calls = int(payload), int(slot), int(calls)
        expected = (PAYLOADS[ordinal // len(modes)], ordinal % len(modes),
                    modes[ordinal % len(modes)])
        if (payload, slot, name) != expected:
            raise ValueError("incorrect payload/slot/mode order")
        if calls != 33:
            raise ValueError("each row must contain exactly 33 complete operations")
        bind, unbind = int(bind), int(unbind)
        if name in ("direct", "ipc"):
            if bind != 0 or unbind != 0:
                raise ValueError("direct and IPC paths require zero hardware binding costs")
        else:
            positive(bind, "bind_cycles")
            positive(unbind, "unbind_cycles")
        samples = []
        for sample in sample_text.split(","):
            parts = sample.split(":")
            if len(parts) != len(COMPONENTS) or any(
                    re.fullmatch(r"[0-9]+", part) is None for part in parts):
                raise ValueError("sample must be total:build:pre:stack:post:verify")
            values = [positive(part, "sample component") for part in parts]
            if values[0] != sum(values[1:]):
                raise ValueError("sample total disagrees with component sum")
            samples.append(dict(zip(COMPONENTS, values)))
        total = sum(s["total"] for s in samples)
        if len(samples) != calls or total > UINT64_MAX:
            raise ValueError("sample count or total disagrees")
        rows.append({"payload_bytes": payload, "slot": slot, "mode": name,
                     "calls": calls, "bind_cycles": bind, "unbind_cycles": unbind,
                     "total_cycles": total, "samples": samples})
    return rows


def operation_summary(samples):
    return {"sample_count": len(samples),
            "median_cycles": statistics.median(s["total"] for s in samples),
            "component_median_cycles": {
                c: statistics.median(s[c] for s in samples) for c in COMPONENTS[1:]}}


def compare(slots, direct_slot, candidate_slot):
    direct, candidate = slots[direct_slot], slots[candidate_slot]
    d, c = direct["recurring"]["median_cycles"], candidate["recurring"]["median_cycles"]
    direct_batch = direct["total_cycles"]
    candidate_batch = candidate["total_cycles"] + candidate["bind_cycles"] + candidate["unbind_cycles"]
    return {"direct_slot": direct_slot, "candidate_slot": candidate_slot,
            "candidate_mode": candidate["mode"],
            "direct_recurring_median_cycles": d,
            "candidate_recurring_median_cycles": c,
            "candidate_over_direct_recurring_cost_ratio": c / d,
            "recurring_excess_cycles": c - d,
            "recurring_overhead_percent": 100 * (c / d - 1),
            "batch_all_operations_including_binding": {
                "calls": direct["calls"], "bootstrap_included": True,
                "direct_operation_cycles": direct_batch,
                "candidate_operation_cycles": candidate["total_cycles"],
                "candidate_bind_cycles": candidate["bind_cycles"],
                "candidate_unbind_cycles": candidate["unbind_cycles"],
                "candidate_total_cycles": candidate_batch,
                "candidate_over_direct_cost_ratio": candidate_batch / direct_batch,
                "excess_cycles": candidate_batch - direct_batch,
                "overhead_percent": 100 * (candidate_batch / direct_batch - 1)}}


def summarize_rows(rows, *, mode="physical"):
    payloads = []
    for payload in PAYLOADS:
        selected = [r for r in rows if r["payload_bytes"] == payload]
        slots = []
        for row in selected:
            summary = {k: v for k, v in row.items() if k != "samples"}
            summary.update(bootstrap_index=0, bootstrap_cycles=row["samples"][0],
                           all_operations=operation_summary(row["samples"]),
                           recurring=operation_summary(row["samples"][1:]))
            slots.append(summary)
        groups = {}
        for name in dict.fromkeys(r["mode"] for r in selected):
            group = [r for r in selected if r["mode"] == name]
            groups[name] = {
                "slots": [r["slot"] for r in group],
                "bootstrap_samples_cycles": [r["samples"][0] for r in group],
                "all_operations": operation_summary([s for r in group for s in r["samples"]]),
                "recurring": operation_summary([s for r in group for s in r["samples"][1:]])}
        payloads.append({"payload_bytes": payload, "slots": slots, "mode_summaries": groups,
                         "primary_hardware_vs_direct": ([compare(slots, 2, 3), compare(slots, 5, 4)]
                                                        if mode == "physical" else []),
                         "secondary_ipc_vs_direct": ([compare(slots, 0, 1), compare(slots, 7, 6)]
                                                      if mode == "physical" else [])})
    return {"raw_sample_count": sum(r["calls"] for r in rows),
            "recurring_sample_count": sum(r["calls"] - 1 for r in rows),
            "payloads": payloads,
            "interpretation": [
                "The primary baseline is equivalent direct in-process execution; IPC is secondary.",
                "Candidate/direct ratios above one mean overhead relative to direct; negative excess means lower observed cost.",
                "Exact first samples are retained separately; cold/order effects are not attributed as speedups.",
                "Recurring comparisons exclude first samples. Full 33-operation batches include first samples and candidate binding/unbinding.",
                "Packet operations include construction, execution, and reply verification. IPC encoding is charged to pre; direct skips RPC encoding and checks.",
                "Request bytes match across every path for each payload/sample; generated reply IP IDs are verified monotonically within separate direct/server stack streams.",
                "In the physical eight-phase design, each stack processes 132 packets per payload and 396 total. Each adjacent direct/candidate pair starts at the same per-stack preceding-packet count and IP-ID position; equal initial IDs are checked at runtime.",
                "The stack component brackets bp_lwip_udp_process for direct, but the full validating service handler for IPC/hardware; it is not a pure lwIP-only comparison.",
                "Six clock reads instrument each path. Instrumentation and independent component medians do not establish uninstrumented latency.",
                "Direct/server initialization, close, comparison setup, and process cleanup are separate, without lifecycle amortization or whole-application-lifetime claims.",
                "Process/address-space/cache differences belong to the observed paths; their effects cannot all be attributed solely to transition hardware.",
                "Both stacks initialize once, persist across batches, and close once. Final server-control synchronization completes before the last direct batch, outside measured operations.",
                "In-memory packets exclude NIC, Ethernet, and wire costs; this establishes no network throughput or arbitrary-application gain.",
                "Equivalent scheduling or CPU-time accounting between IPC and hardware service is not established."]}


def analyze(log, *, mode="physical"):
    log = Path(log)
    raw = log.read_bytes()
    text = raw.decode("utf-8")
    reject_failures(text)
    rows = parse_rows(text, mode=mode)
    lines = text.splitlines()
    complete_index, complete = one_marker(lines, "SEL4_NETWORK_DIRECT_COMPLETE", COMPLETE)
    lifecycle_index, lifecycle = one_marker(lines, "SEL4_NETWORK_DIRECT_LIFECYCLE", LIFECYCLE)
    cleanup_index, cleanup = one_marker(
        lines, "SEL4_NETWORK_DIRECT_CLEANUP",
        r"SEL4_NETWORK_DIRECT_CLEANUP cycles=([0-9]+) process=destroyed")
    test_index, _ = one_marker(lines, "Test SEL4NETWORKDIRECT", re.escape(TEST_PASS))
    suite_index, _ = one_marker(lines, "Test suite", re.escape(SUITE_PASS))
    last_row = max(i for i, line in enumerate(lines) if "SEL4_NETWORK_DIRECT_RAW" in line)
    if not last_row < complete_index < lifecycle_index < cleanup_index < test_index < suite_index:
        raise ValueError("timing rows, lifecycle markers, and verdicts out of order")
    operations, direct_operations, server_operations = (int(v) for v in complete.groups()[:3])
    actual_direct = sum(r["calls"] for r in rows if r["mode"] == "direct")
    actual_server = sum(r["calls"] for r in rows if r["mode"] != "direct")
    if (operations, direct_operations, server_operations) != (
            actual_direct + actual_server, actual_direct, actual_server):
        raise ValueError("complete marker operation counts disagree with rows")
    lifecycle_fields = ("direct_init_cycles", "direct_close_cycles",
                        "server_init_cycles", "server_close_cycles")
    lifecycle_costs = {name: positive(value, name)
                       for name, value in zip(lifecycle_fields, lifecycle.groups())}
    lifecycle_costs.update(setup_cycles=positive(complete[4], "setup_cycles"),
                           cleanup_cycles=positive(cleanup[1], "cleanup_cycles"),
                           process="destroyed", containment={
                               "server_init_cycles": "included in setup_cycles",
                               "server_close_cycles": "outside cleanup_cycles; occurs before final control completion",
                               "direct_init_cycles": "outside setup_cycles",
                               "direct_close_cycles": "outside cleanup_cycles"},
                           interpretation="These intervals overlap where stated; do not add them into an application-lifetime total.")
    if mode == "physical":
        checker = simulator_checker()
        core = [i for i, line in enumerate(lines) if checker.CORE_PASS.search(line)]
        host = [i for i, line in enumerate(lines) if checker.HOST_PASS.search(line)]
        if len(core) != 1 or len(host) != 1 or not suite_index < core[0] < host[0]:
            raise ValueError("expected exactly one ordered seL4 suite/core/host PASS")
    result = {"source": log.name, "source_sha256": hashlib.sha256(raw).hexdigest(),
              "evidence_mode": mode,
              "normalization": {"policy": "none; no heartbeat or guest-record removal"},
              "operations": operations, "direct_operations": direct_operations,
              "server_operations": server_operations, "lifecycle": lifecycle_costs}
    result.update(summarize_rows(rows, mode=mode))
    result["scope"] = (
        "Physical seL4 existing fixed-entry hardware cost relative to equivalent direct in-process lwIP UDP operations; IPC secondary; no retained-thread performance claim; NIC, wire, and whole-application lifetime excluded."
        if mode == "physical" else
        "QEMU equivalent direct/IPC in-memory lwIP UDP correctness only; timing values are emulator diagnostics, not physical or hardware performance evidence; NIC, wire, and whole-application lifetime excluded.")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--physical", action="store_const", const="physical", dest="mode")
    modes.add_argument("--qemu", action="store_const", const="qemu", dest="mode")
    parser.set_defaults(mode="physical")
    args = parser.parse_args()
    try:
        result = analyze(args.log, mode=args.mode)
    except (OSError, UnicodeError, ValueError) as error:
        print("INVALID NETWORK DIRECT EVIDENCE: " + str(error), file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
