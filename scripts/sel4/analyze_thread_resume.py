#!/usr/bin/env python3
"""Validate and summarize same-image protected hardware-thread comparisons.

Physical results first pass the maintained complete seL4 RPC checker. Standalone
simulation is separate mechanism evidence and permits only exact host heartbeat
record removal before the maintained simulator checker validates completion.
"""

import argparse
from functools import lru_cache
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import statistics
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[2]
NORMAL_MARKER = ("SEL4_RPC_THREAD_RESUME modes=fixed,resume,resume,fixed "
                 "work=same-handler route=hardware first=retained lifecycle=excluded")
FAULT_MARKER = ("SEL4_RPC_THREAD_FAULT resumed=verified retry=revoked "
                "record=consumed rebind=verified")
SIM_HEADER = ("BP_RPC_THREAD_BENCH order=FIXED/RESUME/RESUME/FIXED bytes=1024 "
              "timebase=physical-cc0 lifecycle=excluded isolation=not-tested")
SIM_TEST = "mt_protected_rpc_thread_resume_benchmark"
MODES = ("fixed", "resume", "resume", "fixed")
COMPONENTS = ("total", "pre", "service", "post")
UINT64_MAX = (1 << 64) - 1
HEARTBEAT = re.compile(r"ps\.cpp: Heartbeat - Retired [0-9]+ instructions\.\.\.\n")


@lru_cache(maxsize=1)
def simulator_checker():
    path = ROOT / "testing/check_run.py"
    spec = importlib.util.spec_from_file_location("thread_resume_check_run", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _reject_raw_failures(text, *, allow_gpio_shutdown=False):
    """Reject failures before removing anything, including unexpected assertions.

    Known GPIO-finalization lines are only provisionally allowed here; the
    maintained checker must subsequently prove their exact post-PASS placement.
    It also rechecks the normalized text for failures split by a host record.
    """
    checker = simulator_checker()
    if checker.FAIL.search(text) or checker.TIMEOUT.search(text):
        raise ValueError("failure or timeout in raw transcript")
    if "*** FAILURES DETECTED ***" in text or re.search(
            r"Test\s+SEL4IPCRPC0002\s+failed", text):
        raise ValueError("seL4 failure in raw transcript")
    for line in text.splitlines():
        if checker.ERROR.search(line):
            line = line.strip()
            if (not allow_gpio_shutdown
                    or (checker.GPIO_FATAL.fullmatch(line) is None
                        and checker.GPIO_STOP.fullmatch(line) is None
                        and line != "Aborting...")):
                raise ValueError("unexpected raw error or assertion")


def normalize_host_records(text):
    """Remove only the exact host record, including its injected LF.

    It can occur within a guest number. Removing its entire record rejoins
    that number; no guest line, failure, whitespace, or missing row is repaired.
    """
    return HEARTBEAT.subn("", text)


def _require_marker(lines, prefix, expected):
    candidates = [line for line in lines if prefix in line]
    if candidates != [expected]:
        raise ValueError("missing, duplicate, or malformed marker: " + prefix)


def _positive_uint64(value, name):
    parsed = int(value)
    if not 0 < parsed <= UINT64_MAX:
        raise ValueError(name + " must be a positive uint64")
    return parsed


def parse_timing_rows(text, *, standalone_simulation=False):
    """Parse the timing contract; callers still must qualify the whole run.

    Kept separate so synthetic unit fixtures can test strict row handling
    without pretending to be physical measurements.
    """
    lines = text.splitlines()
    if standalone_simulation:
        prefix = "BP_RPC_THREAD_RAW"
        _require_marker(lines, "BP_RPC_THREAD_BENCH", SIM_HEADER)
        expression = (r"BP_RPC_THREAD_RAW slot=([0-9]+) mode=(fixed|resume) "
                      r"calls=([0-9]+) bootstrap=([0-9]+) recurring=([0-9]+) "
                      r"total_cycles=([0-9]+) samples=([0-9:,]+)")
        minimum_calls = 2
    else:
        prefix = "SEL4_RPC_THREAD_RAW"
        _require_marker(lines, "SEL4_RPC_THREAD_RESUME", NORMAL_MARKER)
        expression = (r"SEL4_RPC_THREAD_RAW slot=([0-9]+) mode=(fixed|resume) "
                      r"calls=([0-9]+) total_cycles=([0-9]+) samples=([0-9:,]+)")
        minimum_calls = 64
    candidates = [line for line in lines if prefix in line]
    if len(candidates) != len(MODES):
        raise ValueError("expected exactly four timing rows")

    rows = []
    for expected_slot, (line, expected_mode) in enumerate(zip(candidates, MODES)):
        match = re.fullmatch(expression, line)
        if match is None:
            raise ValueError("malformed timing row")
        groups = match.groups()
        slot, mode, calls = int(groups[0]), groups[1], int(groups[2])
        if (slot, mode) != (expected_slot, expected_mode):
            raise ValueError("rows must follow slot 0/1/2/3 and fixed/resume/resume/fixed")
        if calls < minimum_calls:
            raise ValueError("too few complete calls for selected evidence scope")
        if standalone_simulation:
            if int(groups[3]) != 0 or int(groups[4]) != calls - 1:
                raise ValueError("bootstrap index or recurring count disagrees")
            total_text, sample_text = groups[5:]
        else:
            total_text, sample_text = groups[3:]
        total_cycles = _positive_uint64(total_text, "total_cycles")
        samples = []
        for sample in sample_text.split(","):
            parts = sample.split(":")
            if len(parts) != len(COMPONENTS) or any(
                    re.fullmatch(r"[0-9]+", part) is None for part in parts):
                raise ValueError("each sample must contain total:pre:service:post")
            values = [_positive_uint64(part, "sample component") for part in parts]
            if values[0] != sum(values[1:]):
                raise ValueError("sample total disagrees with component sum")
            samples.append(dict(zip(COMPONENTS, values)))
        if len(samples) != calls or sum(s["total"] for s in samples) != total_cycles:
            raise ValueError("sample count or row total disagrees")
        rows.append({"slot": slot, "mode": mode, "calls": calls,
                     "total_cycles": total_cycles, "samples": samples})
    if len({row["calls"] for row in rows}) != 1:
        raise ValueError("all modes must have the same call count")
    return rows


def summarize_rows(rows):
    summaries = []
    for row in rows:
        recurring = row["samples"][1:]
        summaries.append({
            "slot": row["slot"], "mode": row["mode"],
            "raw_sample_count": row["calls"], "total_cycles": row["total_cycles"],
            "bootstrap_index": 0, "bootstrap_cycles": row["samples"][0],
            "all_operations_median_cycles": statistics.median(
                s["total"] for s in row["samples"]),
            "recurring_sample_count": len(recurring),
            "recurring_median_cycles": statistics.median(s["total"] for s in recurring),
            "recurring_component_median_cycles": {
                component: statistics.median(s[component] for s in recurring)
                for component in COMPONENTS[1:]},
        })
    mode_summaries = {}
    for mode in ("fixed", "resume"):
        selected = [row for row in rows if row["mode"] == mode]
        bootstrap = [row["samples"][0] for row in selected]
        all_samples = [sample for row in selected for sample in row["samples"]]
        recurring = [sample for row in selected for sample in row["samples"][1:]]
        mode_summaries[mode] = {
            "slots": [row["slot"] for row in selected],
            "bootstrap_samples_cycles": bootstrap,
            "bootstrap_median_cycles": statistics.median(s["total"] for s in bootstrap),
            "raw_sample_count": len(all_samples),
            "all_operations_median_cycles": statistics.median(s["total"] for s in all_samples),
            "recurring_sample_count": len(recurring),
            "recurring_median_cycles": statistics.median(s["total"] for s in recurring),
            "recurring_component_median_cycles": {
                component: statistics.median(s[component] for s in recurring)
                for component in COMPONENTS[1:]},
        }
    pairs = []
    for fixed_slot, resume_slot in ((0, 1), (3, 2)):
        fixed, resume = summaries[fixed_slot], summaries[resume_slot]
        pairs.append({
            "fixed_slot": fixed_slot, "resume_slot": resume_slot,
            "fixed_all_operations_median_cycles": fixed["all_operations_median_cycles"],
            "resume_all_operations_median_cycles": resume["all_operations_median_cycles"],
            "fixed_recurring_median_cycles": fixed["recurring_median_cycles"],
            "resume_recurring_median_cycles": resume["recurring_median_cycles"],
            "recurring_median_reduction_percent": round(
                100 * (1 - resume["recurring_median_cycles"]
                       / fixed["recurring_median_cycles"]), 6),
        })
    return {
        "order": list(MODES), "bootstrap_index": 0,
        "calls_per_slot": rows[0]["calls"],
        "raw_sample_count": sum(row["calls"] for row in rows),
        "recurring_sample_count": sum(row["calls"] - 1 for row in rows),
        "slots": summaries, "mode_summaries": mode_summaries,
        "paired_comparisons": pairs,
        "interpretation": [
            "Each exact bootstrap sample is retained separately; its cold/order effect is not attributed as a speedup.",
            "All-operation medians include bootstrap; paired reductions use recurring medians only.",
            "Component medians are independent; adding them is not a total-latency median.",
            "Intervals include complete RPC wrappers and the bounded search; binding/process lifecycle is excluded.",
            "These measurements do not establish an application speedup or equivalent scheduling/CPU accounting.",
        ],
    }


def analyze(log, *, fault_only=False, standalone_simulation=False, simulator_exit_code=0):
    log = Path(log)
    if fault_only and standalone_simulation:
        raise ValueError("fault-only and standalone simulation are separate evidence modes")
    if not standalone_simulation and simulator_exit_code != 0:
        raise ValueError("simulator exit code applies only to standalone simulation")
    raw = log.read_bytes()
    if not standalone_simulation:
        checker = Path(__file__).with_name("check_blackparrot_rpc_result.sh")
        flags = (["--physical", "--fault-injection", "--fault-lifecycle"] if fault_only
                 else ["--physical", "--shared-buffer", "--components", "--lifecycle",
                       "--scheduling", "--caller-badge", "24090"])
        subprocess.run([str(checker), *flags, str(log)], check=True,
                       capture_output=True, text=True)
        if log.read_bytes() != raw:
            raise ValueError("transcript changed while its base qualification ran")

    text = raw.decode("utf-8")
    _reject_raw_failures(text, allow_gpio_shutdown=standalone_simulation)
    removed = 0
    if standalone_simulation:
        text, removed = normalize_host_records(text)
        checker = simulator_checker()
        checker.check_transcript(text, simulator_exit_code, SIM_TEST)
        lines = text.splitlines()
        _require_marker(lines, "[BSG-PASS] protected RPC same-image complete-operation",
                        checker.TEST_MARKERS[SIM_TEST])
        if (sum(bool(checker.CORE_PASS.search(line)) for line in lines) != 1
                or sum(bool(checker.HOST_PASS.search(line)) for line in lines) != 1):
            raise ValueError("expected one core and host PASS in the standalone run")

    result = {
        "source": log.name, "source_sha256": hashlib.sha256(raw).hexdigest(),
        "evidence_mode": ("standalone-simulation" if standalone_simulation
                          else "physical-sel4-fault" if fault_only else "physical-sel4"),
        "normalization": {
            "removed_exact_host_heartbeat_records": removed,
            "normalized_sha256": hashlib.sha256(text.encode("utf-8")).hexdigest(),
        },
    }
    if fault_only:
        _require_marker(text.splitlines(), "SEL4_RPC_THREAD_FAULT", FAULT_MARKER)
        result.update(scope="physical seL4 resumed-thread fault/lifecycle completion",
                      resumed_fault="verified", retry="revoked", record="consumed",
                      rebind="verified")
    else:
        rows = parse_timing_rows(text, standalone_simulation=standalone_simulation)
        result.update(summarize_rows(rows))
        result["scope"] = (
            "standalone simulation of same-image complete operations; not FPGA performance, "
            "seL4 isolation, or scheduling/accounting qualification" if standalone_simulation else
            "physical seL4 same-image complete bounded-service operations; "
            "binding/process lifecycle excluded")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--fault-only", action="store_true")
    mode.add_argument("--standalone-simulation", action="store_true")
    parser.add_argument("--simulator-exit-code", "--exit-code", type=int, default=0)
    args = parser.parse_args()
    try:
        result = analyze(args.log, fault_only=args.fault_only,
                         standalone_simulation=args.standalone_simulation,
                         simulator_exit_code=args.simulator_exit_code)
    except (OSError, UnicodeError, ValueError, subprocess.CalledProcessError) as error:
        detail = str(error)
        if isinstance(error, subprocess.CalledProcessError):
            detail = (error.stderr or error.stdout or detail).strip()
        print("INVALID THREAD RESUME EVIDENCE: " + detail, file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
