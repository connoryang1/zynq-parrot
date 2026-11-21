"""Test strict evidence handling with synthetic timing rows, never measurements.

Physical protocol tests append synthetic rows to retained older full-suite
fixtures only to exercise validation. They do not qualify new hardware runs.
"""

import hashlib
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "thread_resume_analysis", ROOT / "scripts/sel4/analyze_thread_resume.py")
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)
NORMAL_BASE = ROOT / "sel4/results/sel4-integration-fpga-normal.log"
FAULT_BASE = ROOT / "sel4/results/sel4-integration-fpga-fault.log"
SIM_PASS = ("[BSG-PASS] protected RPC same-image complete-operation "
            "thread-resume benchmark\nCORE PASS\nBSG PASS\n")
GPIO = (
    "[12345] %Fatal: bsg_nonsynth_dpi_gpio.sv:64: Assertion failed in TOP.gpio: "
    "BSG ERROR: final block executed before fini() was called\n"
    "%Error: /source/bsg_nonsynth_dpi_gpio.sv:64: Verilog $stop\n"
    "Aborting...\n"
)
HEARTBEAT = "ps.cpp: Heartbeat - Retired 12345 instructions...\n"


def synthetic_rows(calls=64, standalone=False):
    """Known numbers are unit-test fixtures, not observed cycle measurements."""
    rows = []
    for slot, mode in enumerate(MODULE.MODES):
        bootstrap = (9000, 11000, 3000, 4000)[slot]
        recurring_pre = 30 if mode == "fixed" else 29
        samples = [(bootstrap, bootstrap - 1000, 900, 100)]
        samples.extend([(recurring_pre + 70, recurring_pre, 50, 20)] * (calls - 1))
        prefix = "BP_RPC_THREAD_RAW" if standalone else "SEL4_RPC_THREAD_RAW"
        extra = f" bootstrap=0 recurring={calls - 1}" if standalone else ""
        rows.append(f"{prefix} slot={slot} mode={mode} calls={calls}{extra} "
                    f"total_cycles={sum(s[0] for s in samples)} samples="
                    + ",".join(":".join(str(v) for v in sample) for sample in samples))
    return rows


def synthetic_contract(calls=64, standalone=False):
    rows = synthetic_rows(calls, standalone)
    if standalone:
        return MODULE.SIM_HEADER + "\n" + "\n".join(rows) + "\n"
    return "\n".join(rows) + "\n" + MODULE.NORMAL_MARKER + "\n"


class TimingRowTests(unittest.TestCase):
    def test_bootstrap_is_exact_and_not_used_for_paired_reduction(self):
        parsed = MODULE.parse_timing_rows(synthetic_contract())
        result = MODULE.summarize_rows(parsed)
        self.assertEqual(result["raw_sample_count"], 256)
        self.assertEqual(result["recurring_sample_count"], 252)
        self.assertEqual(result["calls_per_slot"], 64)
        self.assertEqual(result["slots"][0]["bootstrap_cycles"],
                         dict(total=9000, pre=8000, service=900, post=100))
        self.assertEqual(result["slots"][1]["bootstrap_cycles"]["total"], 11000)
        self.assertEqual(result["mode_summaries"]["fixed"]["bootstrap_median_cycles"], 6500)
        self.assertEqual(result["mode_summaries"]["resume"]["bootstrap_median_cycles"], 7000)
        self.assertEqual(result["slots"][0]["all_operations_median_cycles"], 100)
        self.assertEqual(result["slots"][1]["recurring_median_cycles"], 99)
        self.assertEqual(result["slots"][1]["recurring_component_median_cycles"],
                         dict(pre=29, service=50, post=20))
        self.assertEqual([(p["fixed_slot"], p["resume_slot"])
                          for p in result["paired_comparisons"]], [(0, 1), (3, 2)])
        self.assertTrue(all(p["recurring_median_reduction_percent"] == 1
                            for p in result["paired_comparisons"]))
        self.assertFalse(any("bootstrap" in key for pair in result["paired_comparisons"]
                             for key in pair))

    def test_missing_duplicate_reordered_or_wrong_mode_rows_are_rejected(self):
        rows = synthetic_rows()
        cases = [rows[:2] + rows[3:], rows + [rows[0]],
                 [rows[1], rows[0], *rows[2:]],
                 [rows[0].replace("mode=fixed", "mode=resume"), *rows[1:]],
                 [rows[0].replace("slot=0", "slot=1"), *rows[1:]]]
        for case in cases:
            with self.subTest(case=cases.index(case)), self.assertRaises(ValueError):
                MODULE.parse_timing_rows("\n".join(case) + "\n" + MODULE.NORMAL_MARKER)

    def test_altered_counts_totals_components_and_integers_are_rejected(self):
        original = synthetic_contract()
        row_total = sum([9000] + [100] * 63)
        cases = [
            original.replace("calls=64", "calls=63", 1),
            original.replace("calls=64", "calls=65", 1),
            original.replace(f"total_cycles={row_total}", f"total_cycles={row_total + 1}", 1),
            original.replace("9000:8000:900:100", "9000:8001:900:100", 1),
            original.replace("100:30:50:20", "100:30:50:0", 1),
            original.replace("100:30:50:20", "100:30:50:-20", 1),
            original.replace("100:30:50:20", "100:30:50:twenty", 1),
            original.replace("9000:8000:900:100", "9000:8000:900", 1),
            original.replace("9000:8000:900:100", "9000:8000:900:100,", 1),
        ]
        for case in cases:
            with self.subTest(case=cases.index(case)), self.assertRaises(ValueError):
                MODULE.parse_timing_rows(case)

    def test_all_mode_call_counts_must_match(self):
        rows = synthetic_rows()
        rows[3] = synthetic_rows(calls=65)[3]
        with self.assertRaises(ValueError):
            MODULE.parse_timing_rows("\n".join(rows) + "\n" + MODULE.NORMAL_MARKER)

    def test_physical_rows_need_64_calls_and_one_exact_marker(self):
        for text in [synthetic_contract(calls=63),
                     synthetic_contract().replace(MODULE.NORMAL_MARKER, ""),
                     synthetic_contract() + MODULE.NORMAL_MARKER + "\n",
                     synthetic_contract().replace("first=retained", "first=discarded")]:
            with self.subTest(text=text[-100:]), self.assertRaises(ValueError):
                MODULE.parse_timing_rows(text)

    def test_standalone_metadata_has_explicit_bootstrap_and_recurring_count(self):
        text = synthetic_contract(calls=8, standalone=True)
        self.assertEqual(len(MODULE.parse_timing_rows(text, standalone_simulation=True)), 4)
        for damaged in [text.replace("bootstrap=0", "bootstrap=1", 1),
                        text.replace("recurring=7", "recurring=8", 1),
                        text.replace(MODULE.SIM_HEADER, ""),
                        text + MODULE.SIM_HEADER + "\n"]:
            with self.subTest(text=damaged[:80]), self.assertRaises(ValueError):
                MODULE.parse_timing_rows(damaged, standalone_simulation=True)


class TranscriptTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.log = Path(self.directory.name) / "synthetic-fixture.log"

    def tearDown(self):
        self.directory.cleanup()

    def analyze_text(self, text, **kwargs):
        self.log.write_bytes(text.encode("utf-8"))
        return MODULE.analyze(self.log, **kwargs)

    def test_physical_protocol_fixture_runs_maintained_full_checker(self):
        # Old measured data supplies only the base-checker protocol fixture.
        # The appended thread rows above are synthetic unit-test numbers.
        text = NORMAL_BASE.read_text() + "\n" + synthetic_contract()
        result = self.analyze_text(text)
        self.assertEqual(result["evidence_mode"], "physical-sel4")
        self.assertEqual(result["raw_sample_count"], 256)
        self.assertEqual(result["source_sha256"], hashlib.sha256(text.encode()).hexdigest())
        self.assertEqual(result["normalization"]["removed_exact_host_heartbeat_records"], 0)

    def test_base_checker_failure_precedes_thread_row_interpretation(self):
        self.log.write_text("invalid fixture without timing rows\n")
        with patch.object(MODULE.subprocess, "run", side_effect=subprocess.CalledProcessError(
                1, ["base-checker"])) as checker:
            with self.assertRaises(subprocess.CalledProcessError):
                MODULE.analyze(self.log)
        command = checker.call_args.args[0]
        self.assertEqual(command[1:-1], ["--physical", "--shared-buffer", "--components",
                                        "--lifecycle", "--scheduling", "--caller-badge", "24090"])

    def test_failed_physical_fixture_cannot_produce_new_ratios(self):
        text = NORMAL_BASE.read_text() + "\n" + synthetic_contract()
        with self.assertRaises(subprocess.CalledProcessError):
            self.analyze_text(text + "\nTest SEL4IPCRPC0002 failed\n")
        with self.assertRaises(ValueError):
            self.analyze_text(text + GPIO)

    def test_fault_only_requires_both_base_gate_and_exact_new_marker(self):
        base = FAULT_BASE.read_text() + "\n"
        result = self.analyze_text(base + MODULE.FAULT_MARKER + "\n", fault_only=True)
        self.assertEqual(result["resumed_fault"], "verified")
        self.assertEqual(result["retry"], "revoked")
        self.assertNotIn("paired_comparisons", result)
        for text in [base, base + (MODULE.FAULT_MARKER + "\n") * 2,
                     base + MODULE.FAULT_MARKER.replace("retry=revoked", "retry=replayed")]:
            with self.subTest(text=text[-100:]), self.assertRaises(ValueError):
                self.analyze_text(text, fault_only=True)
        with self.assertRaises(subprocess.CalledProcessError):
            self.analyze_text(base.replace("SEL4_RPC_FAULT_RECOVERY", "MISSING_RECOVERY")
                              + MODULE.FAULT_MARKER + "\n", fault_only=True)

    def test_standalone_qualifies_markers_and_narrows_scope(self):
        text = synthetic_contract(calls=8, standalone=True) + SIM_PASS
        result = self.analyze_text(text, standalone_simulation=True)
        self.assertEqual(result["raw_sample_count"], 32)
        self.assertEqual(result["recurring_sample_count"], 28)
        self.assertIn("not FPGA performance", result["scope"])
        self.assertEqual(result["normalization"]["removed_exact_host_heartbeat_records"], 0)
        for damaged in [text.replace("CORE PASS", ""), text.replace("BSG PASS", ""),
                        text.replace(SIM_PASS.splitlines()[0], ""),
                        text + "CORE PASS\n", text + SIM_PASS.splitlines()[0] + "\n"]:
            with self.subTest(text=damaged[-150:]), self.assertRaises(ValueError):
                self.analyze_text(damaged, standalone_simulation=True)

    def test_exact_heartbeat_removal_rejoins_embedded_number_and_lf(self):
        clean = synthetic_contract(calls=8, standalone=True) + SIM_PASS
        injected = HEARTBEAT + clean.replace(
            ",100:30:50:20", ",100:3" + HEARTBEAT + "0:50:20", 1)
        result = self.analyze_text(injected, standalone_simulation=True)
        self.assertEqual(result["normalization"]["removed_exact_host_heartbeat_records"], 2)
        self.assertEqual(result["source_sha256"], hashlib.sha256(injected.encode()).hexdigest())
        self.assertEqual(result["normalization"]["normalized_sha256"],
                         hashlib.sha256(clean.encode()).hexdigest())
        self.assertEqual(result["slots"][0]["recurring_median_cycles"], 100)
        normalized, count = MODULE.normalize_host_records(injected)
        self.assertEqual(normalized, clean)
        self.assertEqual(count, 2)

    def test_near_match_host_text_is_not_used_to_repair_a_row(self):
        clean = synthetic_contract(calls=8, standalone=True) + SIM_PASS
        for record in [HEARTBEAT.replace("instructions...", "instructions.."),
                       HEARTBEAT.replace("Retired", "retired"),
                       "some other host message\n"]:
            text = clean.replace(",100:30:50:20", ",100:3" + record + "0:50:20", 1)
            with self.subTest(record=record), self.assertRaises(ValueError):
                self.analyze_text(text, standalone_simulation=True)

    def test_raw_failures_are_rejected_before_normalization(self):
        clean = synthetic_contract(calls=8, standalone=True) + SIM_PASS
        for failure in ["CORE FAIL\n", "BSG FAIL\n", "[BSG-FAIL] fixture\n",
                        "target runtime limit reached\n", "ERROR: fixture\n"]:
            self.log.write_text(clean + HEARTBEAT + failure)
            with self.subTest(failure=failure), patch.object(
                    MODULE, "normalize_host_records", side_effect=AssertionError("must not normalize")):
                with self.assertRaises(ValueError):
                    MODULE.analyze(self.log, standalone_simulation=True)

    def test_failure_reconstructed_after_host_removal_still_rejects(self):
        text = (synthetic_contract(calls=8, standalone=True) + SIM_PASS
                + "CORE" + HEARTBEAT + " FAIL\n")
        with self.assertRaises(ValueError):
            self.analyze_text(text, standalone_simulation=True)

    def test_missing_row_cannot_be_reconstructed_from_heartbeats(self):
        rows = synthetic_rows(calls=8, standalone=True)
        text = MODULE.SIM_HEADER + "\n" + "\n".join(rows[:3]) + "\n" + HEARTBEAT + SIM_PASS
        with self.assertRaises(ValueError):
            self.analyze_text(text, standalone_simulation=True)

    def test_known_shutdown_requires_complete_correctly_ordered_pass(self):
        clean = synthetic_contract(calls=8, standalone=True) + SIM_PASS
        self.analyze_text(clean + GPIO, standalone_simulation=True, simulator_exit_code=2)
        with self.assertRaises(ValueError):
            self.analyze_text(GPIO + clean, standalone_simulation=True, simulator_exit_code=2)
        with self.assertRaises(ValueError):
            self.analyze_text(clean, standalone_simulation=True, simulator_exit_code=2)

    def test_evidence_modes_cannot_be_mixed(self):
        self.log.write_text("not evidence\n")
        with self.assertRaises(ValueError):
            MODULE.analyze(self.log, fault_only=True, standalone_simulation=True)
        with self.assertRaises(ValueError):
            MODULE.analyze(self.log, simulator_exit_code=2)


if __name__ == "__main__":
    unittest.main()
