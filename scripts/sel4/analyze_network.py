#!/usr/bin/env python3
"""Strictly qualify and summarize complete in-memory lwIP UDP operations.

Physical seL4, QEMU correctness, and standalone RTL simulation are separate
evidence modes. Synthetic unit fixtures are not measured performance evidence.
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
PHYSICAL_MODES = ("ipc", "fixed", "resume", "resume", "fixed", "ipc")
FIXED_ONLY_MODES = ("ipc", "fixed", "fixed", "ipc")
SIM_MODES = ("fixed", "resume", "resume", "fixed")
COMPONENTS = ("total", "build", "pre", "stack", "post", "verify")
SIM_TEST = "mt_protected_rpc_network_benchmark"
SIM_COMPLETE = (
    "BP_NETWORK_COMPLETE stack=lwip-2.2.1 protocol=ipv4-udp-echo "
    "interface=memory payloads=64,512,1400 order=fixed,resume,resume,fixed "
    "timebase=physical-cc0 first=retained lifecycle=excluded isolation=not-tested")
SEL4_COMPLETE = (
    r"SEL4_NETWORK_COMPLETE stack=lwip-2\.2\.1 protocol=ipv4-udp-echo "
    r"interface=memory payloads=64,512,1400 operations=([0-9]+) "
    r"checksums=verified payload=verified sequence=verified "
    r"first=retained lifecycle=separate setup_cycles=([0-9]+)")
TEST_PASS = "Test SEL4NETWORK0001 passed"
SUITE_PASS = "Test suite passed. 3 tests passed. 0 tests disabled."
HEARTBEAT = re.compile(r"ps\.cpp: Heartbeat - Retired [0-9]+ instructions\.\.\.\n")
UINT64_MAX = (1 << 64) - 1


@lru_cache(maxsize=1)
def simulator_checker():
    spec = importlib.util.spec_from_file_location(
        "network_check_run", ROOT / "testing/check_run.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def positive(value, field):
    value = int(value)
    if not 0 < value <= UINT64_MAX:
        raise ValueError(field + " must be a positive uint64")
    return value


def one_marker(lines, prefix, expression):
    candidates = [(index, line) for index, line in enumerate(lines) if prefix in line]
    if len(candidates) != 1:
        raise ValueError("expected exactly one " + prefix)
    index, line = candidates[0]
    match = re.fullmatch(expression, line)
    if match is None:
        raise ValueError("malformed marker: " + prefix)
    return index, match


def reject_failures(text, *, standalone=False):
    """Check the raw input before any host-record normalization.

    Standalone GPIO shutdown records remain subject to check_run's exact
    post-PASS exception. Physical board logs never allow that exception.
    """
    checker = simulator_checker()
    if checker.FAIL.search(text) or checker.TIMEOUT.search(text) or re.search(
            r"\*\*\* FAILURES DETECTED \*\*\*|\bTest\s+\S+\s+failed\b"
            r"|\bTest suite failed\b", text, re.I):
        raise ValueError("failure or timeout in transcript")
    for line in text.splitlines():
        if checker.ERROR.search(line):
            stripped = line.strip()
            if not standalone or not (
                    checker.GPIO_FATAL.fullmatch(stripped)
                    or checker.GPIO_STOP.fullmatch(stripped)
                    or stripped == "Aborting..."):
                raise ValueError("unexpected error or assertion in transcript")


def normalize_host_records(text):
    """Remove only exact host heartbeat records, including their injected LF."""
    return HEARTBEAT.subn("", text)


def parse_rows(text, *, mode="physical"):
    """Validate timing rows and workload completion, not the outer verdicts."""
    if mode not in ("physical", "physical-fixed-only", "qemu", "standalone-simulation"):
        raise ValueError("unknown evidence mode")
    standalone = mode == "standalone-simulation"
    modes = (SIM_MODES if standalone else ("ipc", "ipc") if mode == "qemu"
             else FIXED_ONLY_MODES if mode == "physical-fixed-only" else PHYSICAL_MODES)
    prefix = "BP_NETWORK_RAW" if standalone else "SEL4_NETWORK_RAW"
    lines = text.splitlines()
    other_prefix = "SEL4_NETWORK_" if standalone else "BP_NETWORK_"
    if any(other_prefix in line for line in lines):
        raise ValueError("mixed standalone and seL4 network evidence")
    candidates = [(i, line) for i, line in enumerate(lines) if prefix in line]
    if len(candidates) != len(PAYLOADS) * len(modes):
        raise ValueError("unexpected number of timing rows")
    expression = (prefix + r" payload=([0-9]+) slot=([0-9]+) "
                  r"mode=(ipc|fixed|resume) calls=([0-9]+) ")
    expression += (r"bootstrap=([0-9]+) recurring=([0-9]+) total_cycles=([0-9]+) "
                   if standalone else r"bind_cycles=([0-9]+) unbind_cycles=([0-9]+) ")
    expression += r"samples=([0-9:,]+)"
    rows = []
    for ordinal, (_, line) in enumerate(candidates):
        match = re.fullmatch(expression, line)
        if match is None:
            raise ValueError("malformed timing row")
        payload, slot, row_mode, calls, *rest = match.groups()
        payload, slot, calls = int(payload), int(slot), int(calls)
        expected = (PAYLOADS[ordinal // len(modes)], ordinal % len(modes),
                    modes[ordinal % len(modes)])
        if (payload, slot, row_mode) != expected:
            raise ValueError("timing rows have incorrect payload/slot/mode order")
        if (standalone and calls < 3) or (not standalone and calls != 33):
            raise ValueError("wrong complete operation count")
        row = {"payload_bytes": payload, "slot": slot, "mode": row_mode,
               "calls": calls}
        if standalone:
            bootstrap, recurring, total, sample_text = rest
            if int(bootstrap) != 0 or int(recurring) != calls - 1:
                raise ValueError("bootstrap/recurring metadata disagrees")
            declared_total = positive(total, "total_cycles")
        else:
            bind, unbind, sample_text = rest
            bind, unbind = int(bind), int(unbind)
            if row_mode == "ipc":
                if bind != 0 or unbind != 0:
                    raise ValueError("ordinary IPC must have zero hardware binding costs")
            else:
                positive(bind, "bind_cycles")
                positive(unbind, "unbind_cycles")
            row.update(bind_cycles=bind, unbind_cycles=unbind)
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
        total_cycles = sum(s["total"] for s in samples)
        if len(samples) != calls or total_cycles > UINT64_MAX:
            raise ValueError("sample count or total disagrees")
        if standalone and declared_total != total_cycles:
            raise ValueError("row total disagrees with sample sum")
        row.update(samples=samples, total_cycles=total_cycles)
        rows.append(row)
    if len({row["calls"] for row in rows}) != 1:
        raise ValueError("all rows must have equal operation counts")

    lifecycle = {}
    if standalone:
        complete_index, _ = one_marker(lines, "BP_NETWORK_COMPLETE", re.escape(SIM_COMPLETE))
        # The monitor intentionally prints its complete marker before raw rows.
        if complete_index >= candidates[0][0]:
            raise ValueError("standalone complete marker must precede raw rows")
    else:
        complete_index, complete = one_marker(lines, "SEL4_NETWORK_COMPLETE", SEL4_COMPLETE)
        cleanup_index, cleanup = one_marker(
            lines, "SEL4_NETWORK_CLEANUP",
            r"SEL4_NETWORK_CLEANUP cycles=([0-9]+) process=destroyed")
        if not candidates[-1][0] < complete_index < cleanup_index:
            raise ValueError("rows, complete marker, and cleanup are out of order")
        if int(complete[1]) != sum(row["calls"] for row in rows):
            raise ValueError("complete marker operation count disagrees")
        lifecycle = {"setup_cycles": positive(complete[2], "setup_cycles"),
                     "cleanup_cycles": positive(cleanup[1], "cleanup_cycles"),
                     "process": "destroyed"}
    return rows, lifecycle


def timing_summary(samples):
    recurring = samples[1:]
    return {"bootstrap_index": 0, "bootstrap_cycles": samples[0],
            "raw_sample_count": len(samples),
            "all_operations_median_cycles": statistics.median(s["total"] for s in samples),
            "recurring_sample_count": len(recurring),
            "recurring_median_cycles": statistics.median(s["total"] for s in recurring),
            "recurring_cycle_sums": {c: sum(s[c] for s in recurring) for c in COMPONENTS},
            "recurring_component_median_cycles": {
                c: statistics.median(s[c] for s in recurring) for c in COMPONENTS[1:]}}


def summarize_rows(rows, *, mode="physical"):
    results = []
    for payload in PAYLOADS:
        selected = [r for r in rows if r["payload_bytes"] == payload]
        slots = []
        for row in selected:
            summary = {k: v for k, v in row.items() if k != "samples"}
            summary.update(timing_summary(row["samples"]))
            slots.append(summary)
        grouped = {}
        for name in dict.fromkeys(r["mode"] for r in selected):
            group = [r for r in selected if r["mode"] == name]
            all_samples = [s for r in group for s in r["samples"]]
            recurring = [s for r in group for s in r["samples"][1:]]
            grouped[name] = {
                "slots": [r["slot"] for r in group],
                "bootstrap_samples_cycles": [r["samples"][0] for r in group],
                "bootstrap_median_cycles": statistics.median(r["samples"][0]["total"] for r in group),
                "raw_sample_count": len(all_samples),
                "all_operations_median_cycles": statistics.median(s["total"] for s in all_samples),
                "recurring_sample_count": len(recurring),
                "recurring_median_cycles": statistics.median(s["total"] for s in recurring),
                "recurring_component_median_cycles": {
                    c: statistics.median(s[c] for s in recurring) for c in COMPONENTS[1:]}}
        pair_slots = ((0, 1), (1, 2), (0, 2), (5, 4), (4, 3), (5, 3)) if mode == "physical" else (
            ((0, 1), (3, 2)) if mode in ("physical-fixed-only", "standalone-simulation") else ())
        pairs = []
        for baseline_slot, candidate_slot in pair_slots:
            baseline, candidate = slots[baseline_slot], slots[candidate_slot]
            b, c = baseline["recurring_median_cycles"], candidate["recurring_median_cycles"]
            pairs.append({"baseline_slot": baseline_slot, "baseline_mode": baseline["mode"],
                          "candidate_slot": candidate_slot, "candidate_mode": candidate["mode"],
                          "baseline_recurring_median_cycles": b,
                          "candidate_recurring_median_cycles": c,
                          "recurring_median_speedup": b / c,
                          "recurring_median_reduction_percent": 100 * (1 - c / b)})
        results.append({"payload_bytes": payload, "slots": slots,
                        "mode_summaries": grouped, "paired_comparisons": pairs})
    return {"payloads": results, "raw_sample_count": sum(r["calls"] for r in rows),
            "recurring_sample_count": sum(r["calls"] - 1 for r in rows),
            "interpretation": [
                "Exact first samples are retained separately; bootstrap cold/order effects are not attributed as speedups.",
                "All-operation medians include bootstrap; comparisons use recurring medians only.",
                "Component medians are independent and need not add to the total-latency median.",
                "Complete operations include packet construction, RPC, lwIP processing, and reply verification.",
                "Setup, hardware binding/unbinding, and cleanup are separate from packet-operation intervals.",
                "In-memory IPv4 packets exclude NIC, Ethernet, and wire costs; no network throughput or arbitrary-application gain is established.",
                "This workload does not establish equivalent scheduling or CPU-time accounting between IPC and hardware service."]}


def analyze(log, *, mode="physical", simulator_exit_code=0):
    log = Path(log)
    raw = log.read_bytes()
    text = raw.decode("utf-8")
    standalone = mode == "standalone-simulation"
    if not standalone and simulator_exit_code != 0:
        raise ValueError("simulator exit code applies only to standalone simulation")
    reject_failures(text, standalone=standalone)
    removed = 0
    checker = simulator_checker()
    if standalone:
        text, removed = normalize_host_records(text)
        reject_failures(text, standalone=True)
        checker.check_transcript(text, simulator_exit_code, SIM_TEST)
    lines = text.splitlines()
    rows, lifecycle = parse_rows(text, mode=mode)
    if standalone:
        pass_index, _ = one_marker(lines, "[BSG-PASS] lwIP UDP", re.escape(checker.TEST_MARKERS[SIM_TEST]))
        row_indices = [i for i, line in enumerate(lines) if "BP_NETWORK_RAW" in line]
        if row_indices[-1] >= pass_index:
            raise ValueError("benchmark PASS precedes its timing rows")
    else:
        pass_index, _ = one_marker(lines, "Test SEL4NETWORK", re.escape(TEST_PASS))
        suite_index, _ = one_marker(lines, "Test suite", re.escape(SUITE_PASS))
        cleanup_index = next(i for i, line in enumerate(lines) if "SEL4_NETWORK_CLEANUP" in line)
        if not cleanup_index < pass_index < suite_index:
            raise ValueError("cleanup and seL4 verdicts out of order")
    if mode != "qemu":
        core = [i for i, line in enumerate(lines) if checker.CORE_PASS.search(line)]
        host = [i for i, line in enumerate(lines) if checker.HOST_PASS.search(line)]
        if len(core) != 1 or len(host) != 1 or not pass_index < core[0] < host[0]:
            raise ValueError("expected one ordered benchmark/core/host PASS")
        if mode in ("physical", "physical-fixed-only") and suite_index >= core[0]:
            raise ValueError("seL4 suite must complete before CORE PASS")
    result = {"source": log.name, "source_sha256": hashlib.sha256(raw).hexdigest(),
              "evidence_mode": mode, "normalization": {
                  "removed_exact_host_heartbeat_records": removed,
                  "normalized_sha256": hashlib.sha256(text.encode()).hexdigest()},
              "lifecycle": lifecycle}
    result.update(summarize_rows(rows, mode=mode))
    result["scope"] = {
        "physical": "Physical seL4 complete in-memory lwIP UDP packet operations; NIC and wire excluded; scheduling/accounting equivalence not established.",
        "physical-fixed-only": "Physical seL4 existing fixed-entry hardware control for complete in-memory lwIP UDP packet operations; no retained-thread performance claim; NIC and wire excluded; scheduling/accounting equivalence not established.",
        "qemu": "QEMU software IPC correctness only; timing values are emulator diagnostics, not physical or hardware performance evidence; NIC and wire excluded.",
        "standalone-simulation": "Standalone RTL simulation mechanism pilot; not FPGA performance, seL4 isolation, or scheduling/accounting qualification; NIC and wire excluded."
    }[mode]
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--physical", action="store_const", const="physical", dest="mode")
    modes.add_argument("--physical-fixed-only", action="store_const", const="physical-fixed-only", dest="mode")
    modes.add_argument("--qemu", action="store_const", const="qemu", dest="mode")
    modes.add_argument("--standalone-simulation", action="store_const", const="standalone-simulation", dest="mode")
    parser.set_defaults(mode="physical")
    parser.add_argument("--simulator-exit-code", "--exit-code", type=int, default=0)
    args = parser.parse_args()
    try:
        result = analyze(args.log, mode=args.mode, simulator_exit_code=args.simulator_exit_code)
    except (OSError, UnicodeError, ValueError) as error:
        print("INVALID NETWORK EVIDENCE: " + str(error), file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
