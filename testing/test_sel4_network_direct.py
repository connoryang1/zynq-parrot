"""Synthetic protocol tests for the direct-reference network analyzer.

These invented cycle values test evidence handling, not benchmark performance.
Actual transcripts must independently satisfy the complete qualification gates.
"""

import hashlib
import importlib.util
from pathlib import Path
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "network_direct_analysis", ROOT / "scripts/sel4/analyze_network_direct.py")
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


def synthetic_rows(mode="physical", *, modes_override=None):
    modes = modes_override if modes_override is not None else (
        MODULE.PHYSICAL_MODES if mode == "physical" else MODULE.QEMU_MODES)
    rows = []
    for payload in MODULE.PAYLOADS:
        for slot, name in enumerate(modes):
            bootstrap = (9000 + slot * 1000, 8000 + slot * 1000, 100, 500, 200, 200)
            pre = {"direct": 10, "ipc": 50, "fixed": 20}[name]
            recurring = (90 + pre, 10, pre, 60, 10, 10)
            samples = [bootstrap] + [recurring] * 32
            rows.append(f"SEL4_NETWORK_DIRECT_RAW payload={payload} slot={slot} "
                        f"mode={name} calls=33 bind_cycles={200 if name == 'fixed' else 0} "
                        f"unbind_cycles={100 if name == 'fixed' else 0} samples="
                        + ",".join(":".join(str(v) for v in sample) for sample in samples))
    return rows


def fixture(mode="physical"):
    operations, direct_operations, server_operations = (792, 396, 396) if mode == "physical" else (396, 198, 198)
    return ("\n".join(synthetic_rows(mode)) + "\n"
            "SEL4_NETWORK_DIRECT_COMPLETE stack=lwip-2.2.1 protocol=ipv4-udp-echo "
            "interface=memory payloads=64,512,1400 "
            f"operations={operations} direct_operations={direct_operations} server_operations={server_operations} "
            "checksums=verified payload=verified input=matched "
            "first=retained lifecycle=separate setup_cycles=10000\n"
            "SEL4_NETWORK_DIRECT_LIFECYCLE direct_init_cycles=100 direct_close_cycles=80 "
            "server_init_cycles=500 server_close_cycles=90\n"
            "SEL4_NETWORK_DIRECT_CLEANUP cycles=3000 process=destroyed\n"
            + MODULE.TEST_PASS + "\n" + MODULE.SUITE_PASS + "\n"
            + ("CORE PASS\nBSG PASS\n" if mode == "physical" else ""))


class RowTests(unittest.TestCase):
    def test_primary_direct_cost_and_secondary_ipc_comparisons(self):
        rows = MODULE.parse_rows("\n".join(synthetic_rows()))
        result = MODULE.summarize_rows(rows)
        self.assertEqual(result["raw_sample_count"], 792)
        self.assertEqual(result["recurring_sample_count"], 768)
        for payload in result["payloads"]:
            slots = payload["slots"]
            self.assertEqual(slots[0]["bootstrap_cycles"],
                             dict(total=9000, build=8000, pre=100, stack=500, post=200, verify=200))
            self.assertEqual(slots[3]["bootstrap_cycles"]["total"], 12000)
            self.assertEqual(slots[3]["recurring"]["component_median_cycles"],
                             dict(build=10, pre=20, stack=60, post=10, verify=10))
            primary = payload["primary_hardware_vs_direct"]
            self.assertEqual([(p["direct_slot"], p["candidate_slot"]) for p in primary], [(2, 3), (5, 4)])
            self.assertAlmostEqual(primary[0]["candidate_over_direct_recurring_cost_ratio"], 1.1)
            self.assertEqual(primary[0]["recurring_excess_cycles"], 10)
            self.assertAlmostEqual(primary[0]["recurring_overhead_percent"], 10)
            batch = primary[0]["batch_all_operations_including_binding"]
            self.assertEqual(batch["calls"], 33)
            self.assertTrue(batch["bootstrap_included"])
            self.assertEqual(batch["direct_operation_cycles"], 14200)
            self.assertEqual(batch["candidate_operation_cycles"], 15520)
            self.assertEqual(batch["candidate_total_cycles"], 15820)
            self.assertAlmostEqual(batch["candidate_over_direct_cost_ratio"], 15820 / 14200)
            secondary = payload["secondary_ipc_vs_direct"]
            self.assertEqual([(p["direct_slot"], p["candidate_slot"]) for p in secondary], [(0, 1), (7, 6)])
            self.assertAlmostEqual(secondary[0]["candidate_over_direct_recurring_cost_ratio"], 1.4)
            self.assertFalse(any("speedup" in key for pair in primary + secondary for key in pair))

    def test_qemu_summary_has_no_performance_comparisons(self):
        rows = MODULE.parse_rows("\n".join(synthetic_rows("qemu")), mode="qemu")
        result = MODULE.summarize_rows(rows, mode="qemu")
        self.assertEqual(result["raw_sample_count"], 396)
        self.assertEqual(result["recurring_sample_count"], 384)
        for payload in result["payloads"]:
            self.assertEqual(payload["primary_hardware_vs_direct"], [])
            self.assertEqual(payload["secondary_ipc_vs_direct"], [])
            self.assertEqual(list(payload["mode_summaries"]), ["direct", "ipc"])

    def test_row_loss_duplication_order_payload_and_mode_are_strict(self):
        for mode in ("physical", "qemu"):
            rows = synthetic_rows(mode)
            cases = [rows[1:], rows + [rows[0]], [rows[1], rows[0], *rows[2:]],
                     [rows[0].replace("payload=64", "payload=65"), *rows[1:]],
                     [rows[0].replace("slot=0", "slot=1"), *rows[1:]],
                     [rows[0].replace("mode=direct", "mode=ipc"), *rows[1:]]]
            for case in cases:
                with self.subTest(mode=mode, case=cases.index(case)), self.assertRaises(ValueError):
                    MODULE.parse_rows("\n".join(case), mode=mode)

    def test_components_counts_and_integer_bounds(self):
        original = "\n".join(synthetic_rows())
        cases = [original.replace("calls=33", "calls=32", 1),
                 original.replace("calls=33", "calls=34", 1),
                 original.replace("9000:8000:100:500:200:200", "9000:8001:100:500:200:200", 1),
                 original.replace("100:10:10:60:10:10", "90:0:10:60:10:10", 1),
                 original.replace("100:10:10:60:10:10", "100:10:10:60:10:-10", 1),
                 original.replace("9000:8000:100:500:200:200", "9000:8000:100:500:200", 1),
                 original.replace("samples=", "samples=,", 1),
                 original.replace("9000:8000:100:500:200:200", "18446744073709551616:8000:100:500:200:200", 1)]
        for case in cases:
            with self.subTest(case=cases.index(case)), self.assertRaises(ValueError):
                MODULE.parse_rows(case)

    def test_binding_is_only_for_hardware(self):
        original = "\n".join(synthetic_rows())
        cases = [original.replace("bind_cycles=0", "bind_cycles=1", 1),
                 original.replace("unbind_cycles=0", "unbind_cycles=1", 1),
                 original.replace("bind_cycles=200", "bind_cycles=0", 1),
                 original.replace("unbind_cycles=100", "unbind_cycles=0", 1)]
        for case in cases:
            with self.subTest(case=cases.index(case)), self.assertRaises(ValueError):
                MODULE.parse_rows(case)

    def test_evidence_modes_and_old_formats_cannot_mix(self):
        with self.assertRaises(ValueError):
            MODULE.parse_rows("\n".join(synthetic_rows("qemu")))
        with self.assertRaises(ValueError):
            MODULE.parse_rows("\n".join(synthetic_rows()), mode="qemu")
        for other in ("SEL4_NETWORK_RAW payload=64", "SEL4_NETWORK_COMPLETE", "BP_NETWORK_RAW"):
            with self.subTest(other=other), self.assertRaises(ValueError):
                MODULE.parse_rows("\n".join(synthetic_rows()) + "\n" + other)


class TranscriptTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.log = Path(self.directory.name) / "synthetic-network-direct.log"

    def tearDown(self):
        self.directory.cleanup()

    def analyze(self, text, mode="physical"):
        self.log.write_bytes(text.encode())
        return MODULE.analyze(self.log, mode=mode)

    def test_physical_provenance_counts_scope_and_lifecycle(self):
        text = fixture()
        result = self.analyze(text)
        self.assertEqual(result["source_sha256"], hashlib.sha256(text.encode()).hexdigest())
        self.assertEqual((result["operations"], result["direct_operations"], result["server_operations"]),
                         (792, 396, 396))
        self.assertIn("relative to equivalent direct", result["scope"])
        self.assertIn("IPC secondary", result["scope"])
        self.assertIn("no retained-thread performance claim", result["scope"])
        self.assertIn("NIC, wire, and whole-application lifetime excluded", result["scope"])
        lifecycle = result["lifecycle"]
        self.assertEqual(lifecycle["direct_init_cycles"], 100)
        self.assertEqual(lifecycle["direct_close_cycles"], 80)
        self.assertEqual(lifecycle["server_init_cycles"], 500)
        self.assertEqual(lifecycle["server_close_cycles"], 90)
        self.assertEqual(lifecycle["setup_cycles"], 10000)
        self.assertEqual(lifecycle["cleanup_cycles"], 3000)
        self.assertEqual(lifecycle["containment"]["server_init_cycles"], "included in setup_cycles")
        self.assertIn("outside cleanup_cycles", lifecycle["containment"]["server_close_cycles"])
        self.assertNotIn("lifetime_total", lifecycle)

    def test_qemu_exact_counts_and_correctness_only_scope(self):
        result = self.analyze(fixture("qemu"), "qemu")
        self.assertEqual((result["operations"], result["direct_operations"], result["server_operations"]),
                         (396, 198, 198))
        self.assertIn("correctness only", result["scope"])
        self.assertIn("not physical or hardware performance", result["scope"])
        self.assertTrue(all(not p["primary_hardware_vs_direct"]
                            and not p["secondary_ipc_vs_direct"] for p in result["payloads"]))

    def test_exact_complete_counts_and_matched_input_required(self):
        original = fixture()
        for before, after in [("operations=792", "operations=791"),
                              ("direct_operations=396", "direct_operations=395"),
                              ("server_operations=396", "server_operations=395"),
                              ("input=matched", "input=different"),
                              ("checksums=verified", "checksums=unchecked"),
                              ("first=retained", "first=discarded"),
                              ("setup_cycles=10000", "setup_cycles=0")]:
            with self.subTest(before=before), self.assertRaises(ValueError):
                self.analyze(original.replace(before, after, 1))

    def test_lifecycle_fields_must_be_present_positive_and_unique(self):
        original = fixture()
        lifecycle = next(line for line in original.splitlines() if "DIRECT_LIFECYCLE" in line)
        cases = [original.replace(lifecycle, ""), original + lifecycle + "\n"]
        for field, value in [("direct_init_cycles", 100), ("direct_close_cycles", 80),
                             ("server_init_cycles", 500), ("server_close_cycles", 90)]:
            cases.append(original.replace(f"{field}={value}", f"{field}=0", 1))
        for damaged in cases:
            with self.subTest(case=cases.index(damaged)), self.assertRaises(ValueError):
                self.analyze(damaged)

    def test_complete_cleanup_test_suite_and_core_host_verdicts_required(self):
        original = fixture()
        markers = [next(line for line in original.splitlines() if "DIRECT_COMPLETE" in line),
                   next(line for line in original.splitlines() if "DIRECT_CLEANUP" in line),
                   MODULE.TEST_PASS, MODULE.SUITE_PASS, "CORE PASS", "BSG PASS"]
        for marker in markers:
            for damaged in (original.replace(marker, ""), original + marker + "\n"):
                with self.subTest(marker=marker), self.assertRaises(ValueError):
                    self.analyze(damaged)
        for before, after in [("3 tests passed", "2 tests passed"),
                              ("0 tests disabled", "1 tests disabled"),
                              ("process=destroyed", "process=running"),
                              ("cycles=3000", "cycles=0")]:
            with self.subTest(before=before), self.assertRaises(ValueError):
                self.analyze(original.replace(before, after))

    def test_markers_and_verdicts_have_strict_order(self):
        original = fixture()
        lines = original.splitlines()
        for first, second in [(23, 24), (24, 25), (25, 26), (26, 27), (27, 28), (28, 29), (29, 30)]:
            swapped = lines.copy()
            swapped[first], swapped[second] = swapped[second], swapped[first]
            with self.subTest(first=first), self.assertRaises(ValueError):
                self.analyze("\n".join(swapped) + "\n")

    def test_failures_and_gpio_exception_rejected_before_interpretation(self):
        original = fixture()
        failures = ["Test SEL4NETWORKDIRECT0001 failed\n", "CORE FAIL\n", "BSG FAIL\n",
                    "ERROR: packet operation\n", "runtime limit reached\n",
                    "%Fatal: bsg_nonsynth_dpi_gpio.sv:64: Assertion failed: "
                    "BSG ERROR: final block executed before fini() was called\n",
                    "*** FAILURES DETECTED ***\n"]
        for failure in failures:
            with self.subTest(failure=failure), self.assertRaises(ValueError):
                self.analyze(original + failure)

    def test_no_host_record_repair_and_physical_qemu_rows_do_not_mix(self):
        heartbeat = "ps.cpp: Heartbeat - Retired 12345 instructions...\n"
        with self.assertRaises(ValueError):
            self.analyze(fixture().replace("samples=9000", "samples=90" + heartbeat + "00", 1))
        with self.assertRaises(ValueError):
            self.analyze(fixture("qemu"))
        with self.assertRaises(ValueError):
            self.analyze(fixture(), "qemu")

    def test_superseded_six_phase_physical_shape_is_rejected(self):
        old_modes = ("direct", "ipc", "fixed", "fixed", "ipc", "direct")
        old_rows = synthetic_rows(modes_override=old_modes)
        self.assertEqual(len(old_rows), 18)
        old_tail = "\n".join(fixture().splitlines()[24:])
        old_tail = old_tail.replace("operations=792", "operations=594", 1)
        old_tail = old_tail.replace("direct_operations=396", "direct_operations=198", 1)
        old_text = "\n".join(old_rows) + "\n" + old_tail + "\n"
        with self.assertRaises(ValueError):
            self.analyze(old_text)
        with self.assertRaises(ValueError):
            MODULE.parse_rows("\n".join(old_rows))

    def test_equal_reuse_and_adjacent_state_contract_is_explicit(self):
        result = self.analyze(fixture())
        interpretation = " ".join(result["interpretation"])
        self.assertIn("132 packets per payload and 396 total", interpretation)
        self.assertIn("same per-stack preceding-packet count and IP-ID position", interpretation)
        self.assertIn("equal initial IDs are checked at runtime", interpretation)


if __name__ == "__main__":
    unittest.main()
