"""Synthetic protocol fixtures for the lwIP analyzer, never cycle measurements.

Fixtures exercise transcript acceptance and rejection without qualifying an
FPGA, QEMU, or simulator run. Actual retained transcripts are checked separately.
"""

import hashlib
import importlib.util
from pathlib import Path
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("network_analysis", ROOT / "scripts/sel4/analyze_network.py")
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)
HEARTBEAT = "ps.cpp: Heartbeat - Retired 123456 instructions...\n"
SIM_PASS = "[BSG-PASS] lwIP UDP complete operations over fixed/resumed hardware threads"
GPIO = (
    "[12345] %Fatal: bsg_nonsynth_dpi_gpio.sv:64: Assertion failed in TOP.gpio: "
    "BSG ERROR: final block executed before fini() was called\n"
    "%Error: /source/bsg_nonsynth_dpi_gpio.sv:64: Verilog $stop\n"
    "Aborting...\n")


def synthetic_rows(mode="physical", calls=None):
    standalone = mode == "standalone-simulation"
    modes = (MODULE.SIM_MODES if standalone else ("ipc", "ipc") if mode == "qemu"
             else MODULE.FIXED_ONLY_MODES if mode == "physical-fixed-only" else MODULE.PHYSICAL_MODES)
    calls = (3 if standalone else 33) if calls is None else calls
    rows = []
    for payload in MODULE.PAYLOADS:
        for slot, name in enumerate(modes):
            # Deliberately different cold/order costs cannot become speedups.
            bootstrap = (9000 + slot * 1000, 8000 + slot * 1000, 100, 500, 200, 200)
            pre = {"ipc": 40, "fixed": 30, "resume": 29}[name]
            recurring = (pre + 90, 10, pre, 50, 20, 10)
            samples = [bootstrap] + [recurring] * (calls - 1)
            prefix = "BP_NETWORK_RAW" if standalone else "SEL4_NETWORK_RAW"
            metadata = (f"bootstrap=0 recurring={calls - 1} total_cycles={sum(s[0] for s in samples)}"
                        if standalone else
                        f"bind_cycles={0 if name == 'ipc' else 200} unbind_cycles={0 if name == 'ipc' else 100}")
            rows.append(f"{prefix} payload={payload} slot={slot} mode={name} calls={calls} "
                        + metadata + " samples="
                        + ",".join(":".join(str(v) for v in s) for s in samples))
    return rows


def fixture(mode="physical", calls=None):
    rows = synthetic_rows(mode, calls)
    if mode == "standalone-simulation":
        return (MODULE.SIM_COMPLETE + "\n" + "\n".join(rows) + "\n"
                + SIM_PASS + "\nCORE PASS\nBSG PASS\n")
    operations = 198 if mode == "qemu" else 396 if mode == "physical-fixed-only" else 594
    complete = (
        "SEL4_NETWORK_COMPLETE stack=lwip-2.2.1 protocol=ipv4-udp-echo "
        "interface=memory payloads=64,512,1400 operations=" + str(operations)
        + " checksums=verified payload=verified sequence=verified "
        "first=retained lifecycle=separate setup_cycles=12345\n")
    return ("\n".join(rows) + "\n" + complete
            + "SEL4_NETWORK_CLEANUP cycles=5432 process=destroyed\n"
            + MODULE.TEST_PASS + "\n" + MODULE.SUITE_PASS + "\n"
            + ("CORE PASS\nBSG PASS\n" if mode in ("physical", "physical-fixed-only") else ""))


class NetworkAnalyzerTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.log = Path(self.directory.name) / "synthetic-network-fixture.log"

    def tearDown(self):
        self.directory.cleanup()

    def analyze(self, text, mode="physical", **kwargs):
        self.log.write_bytes(text.encode())
        return MODULE.analyze(self.log, mode=mode, **kwargs)

    def test_physical_bootstrap_components_lifecycle_and_pairing(self):
        text = fixture()
        result = self.analyze(text)
        self.assertEqual(result["raw_sample_count"], 594)
        self.assertEqual(result["recurring_sample_count"], 576)
        self.assertEqual(result["source_sha256"], hashlib.sha256(text.encode()).hexdigest())
        self.assertEqual(result["lifecycle"], dict(setup_cycles=12345, cleanup_cycles=5432, process="destroyed"))
        for payload in result["payloads"]:
            slots = payload["slots"]
            self.assertEqual(slots[0]["bootstrap_cycles"],
                             dict(total=9000, build=8000, pre=100, stack=500, post=200, verify=200))
            self.assertEqual(slots[1]["bootstrap_cycles"]["total"], 10000)
            self.assertEqual(slots[0]["recurring_median_cycles"], 130)
            self.assertEqual(slots[2]["recurring_component_median_cycles"],
                             dict(build=10, pre=29, stack=50, post=20, verify=10))
            self.assertEqual(slots[1]["bind_cycles"], 200)
            self.assertEqual(slots[0]["unbind_cycles"], 0)
            pairs = payload["paired_comparisons"]
            self.assertEqual([(p["baseline_slot"], p["candidate_slot"]) for p in pairs],
                             [(0, 1), (1, 2), (0, 2), (5, 4), (4, 3), (5, 3)])
            self.assertAlmostEqual(pairs[1]["recurring_median_speedup"], 120 / 119)
            self.assertFalse(any("bootstrap" in k for p in pairs for k in p))
            self.assertEqual(len(payload["mode_summaries"]["resume"]["bootstrap_samples_cycles"]), 2)
        self.assertIn("NIC and wire excluded", result["scope"])

    def test_qemu_correctness_has_no_speedup_claims(self):
        result = self.analyze(fixture("qemu"), "qemu")
        self.assertEqual(result["raw_sample_count"], 198)
        self.assertEqual(result["recurring_sample_count"], 192)
        self.assertIn("correctness only", result["scope"])
        for payload in result["payloads"]:
            self.assertEqual(payload["paired_comparisons"], [])
            self.assertEqual(list(payload["mode_summaries"]), ["ipc"])

    def test_physical_fixed_only_counts_pairing_and_scope(self):
        result = self.analyze(fixture("physical-fixed-only"), "physical-fixed-only")
        self.assertEqual(result["evidence_mode"], "physical-fixed-only")
        self.assertEqual(result["raw_sample_count"], 396)
        self.assertEqual(result["recurring_sample_count"], 384)
        self.assertIn("existing fixed-entry hardware control", result["scope"])
        self.assertIn("no retained-thread performance claim", result["scope"])
        self.assertEqual(result["lifecycle"]["cleanup_cycles"], 5432)
        for payload in result["payloads"]:
            self.assertEqual([s["mode"] for s in payload["slots"]], ["ipc", "fixed", "fixed", "ipc"])
            self.assertEqual(list(payload["mode_summaries"]), ["ipc", "fixed"])
            self.assertEqual([(p["baseline_slot"], p["candidate_slot"])
                              for p in payload["paired_comparisons"]], [(0, 1), (3, 2)])

    def test_physical_modes_reject_each_others_rows(self):
        with self.assertRaises(ValueError):
            self.analyze(fixture("physical-fixed-only"))
        with self.assertRaises(ValueError):
            self.analyze(fixture(), "physical-fixed-only")

    def test_fixed_only_requires_all_physical_gates(self):
        original = fixture("physical-fixed-only")
        cases = [original.replace("operations=396", "operations=594"),
                 original.replace("bind_cycles=200", "bind_cycles=0", 1),
                 original.replace("unbind_cycles=100", "unbind_cycles=0", 1),
                 original.replace("bind_cycles=0", "bind_cycles=1", 1),
                 original.replace("mode=fixed", "mode=resume", 1),
                 original.replace("calls=33", "calls=32", 1),
                 original.replace("setup_cycles=12345", "setup_cycles=0"),
                 original.replace("SEL4_NETWORK_CLEANUP cycles=5432 process=destroyed", ""),
                 original.replace(MODULE.TEST_PASS, ""),
                 original.replace(MODULE.SUITE_PASS, ""),
                 original.replace("CORE PASS", ""), original.replace("BSG PASS", ""),
                 original + GPIO]
        for damaged in cases:
            with self.subTest(case=cases.index(damaged)), self.assertRaises(ValueError):
                self.analyze(damaged, "physical-fixed-only")

    def test_standalone_scope_and_total(self):
        result = self.analyze(fixture("standalone-simulation"), "standalone-simulation")
        self.assertEqual(result["raw_sample_count"], 36)
        self.assertEqual(result["recurring_sample_count"], 24)
        self.assertEqual(result["lifecycle"], {})
        self.assertIn("not FPGA performance, seL4 isolation", result["scope"])
        self.assertEqual(len(result["payloads"][0]["paired_comparisons"]), 2)

    def test_missing_duplicate_reordered_or_incorrect_rows(self):
        for mode in ("physical", "physical-fixed-only", "qemu", "standalone-simulation"):
            original = fixture(mode)
            rows = synthetic_rows(mode)
            cases = [original.replace(rows[0] + "\n", "", 1),
                     original.replace(rows[0], rows[0] + "\n" + rows[0], 1),
                     original.replace(rows[0] + "\n" + rows[1], rows[1] + "\n" + rows[0], 1),
                     original.replace("payload=64", "payload=65", 1),
                     original.replace("slot=0", "slot=1", 1)]
            for damaged in cases:
                with self.subTest(mode=mode, case=cases.index(damaged)), self.assertRaises(ValueError):
                    self.analyze(damaged, mode)

    def test_counts_components_and_integer_contract(self):
        original = fixture()
        cases = [original.replace("calls=33", "calls=32", 1),
                 original.replace("calls=33", "calls=34", 1),
                 original.replace("9000:8000:100:500:200:200", "9000:8001:100:500:200:200", 1),
                 original.replace("130:10:40:50:20:10", "120:0:40:50:20:10", 1),
                 original.replace("130:10:40:50:20:10", "130:10:40:50:20:-10", 1),
                 original.replace("130:10:40:50:20:10", "130:10:40:50:20:ten", 1),
                 original.replace("9000:8000:100:500:200:200", "9000:8000:100:500:200", 1),
                 original.replace("samples=", "samples=,", 1),
                 original.replace("9000:8000:100:500:200:200", "18446744073709551616:8000:100:500:200:200", 1)]
        for damaged in cases:
            with self.subTest(case=cases.index(damaged)), self.assertRaises(ValueError):
                self.analyze(damaged)

    def test_binding_contract(self):
        for text in [fixture().replace("bind_cycles=0", "bind_cycles=1", 1),
                     fixture().replace("unbind_cycles=0", "unbind_cycles=1", 1),
                     fixture().replace("bind_cycles=200", "bind_cycles=0", 1),
                     fixture().replace("unbind_cycles=100", "unbind_cycles=0", 1)]:
            with self.subTest(text=text[:120]), self.assertRaises(ValueError):
                self.analyze(text)

    def test_standalone_metadata_and_matching_call_counts(self):
        original = fixture("standalone-simulation")
        cases = [original.replace("bootstrap=0", "bootstrap=1", 1),
                 original.replace("recurring=2", "recurring=3", 1),
                 original.replace("total_cycles=9240", "total_cycles=9241", 1),
                 fixture("standalone-simulation", calls=2),
                 original.replace(synthetic_rows("standalone-simulation")[0],
                                  synthetic_rows("standalone-simulation", calls=4)[0], 1)]
        for damaged in cases:
            with self.subTest(case=cases.index(damaged)), self.assertRaises(ValueError):
                self.analyze(damaged, "standalone-simulation")

    def test_complete_cleanup_markers_and_order(self):
        original = fixture()
        complete = next(line for line in original.splitlines() if "SEL4_NETWORK_COMPLETE" in line)
        cleanup = "SEL4_NETWORK_CLEANUP cycles=5432 process=destroyed"
        cases = [original.replace(complete + "\n", ""), original + complete + "\n",
                 original.replace("operations=594", "operations=593"),
                 original.replace("first=retained", "first=discarded"),
                 original.replace("checksums=verified", "checksums=unchecked"),
                 original.replace("setup_cycles=12345", "setup_cycles=0"),
                 original.replace(cleanup + "\n", ""), original + cleanup + "\n",
                 original.replace("cycles=5432", "cycles=0"),
                 original.replace("process=destroyed", "process=running"),
                 original.replace(complete + "\n" + cleanup, cleanup + "\n" + complete)]
        for damaged in cases:
            with self.subTest(case=cases.index(damaged)), self.assertRaises(ValueError):
                self.analyze(damaged)

    def test_incomplete_verdicts_and_errors_fail_closed(self):
        original = fixture()
        cases = [original.replace(MODULE.TEST_PASS, ""), original + MODULE.TEST_PASS + "\n",
                 original.replace(MODULE.SUITE_PASS, ""), original + MODULE.SUITE_PASS + "\n",
                 original.replace("3 tests passed", "2 tests passed"),
                 original.replace("0 tests disabled", "1 tests disabled"),
                 original.replace("CORE PASS", ""), original.replace("BSG PASS", ""),
                 original + "CORE PASS\n", original + "BSG PASS\n",
                 original + "Test SEL4NETWORK0001 failed\n", original + "CORE FAIL\n",
                 original + "ERROR: packet operation\n", original + "runtime limit reached\n",
                 original + GPIO]
        for damaged in cases:
            with self.subTest(case=cases.index(damaged)), self.assertRaises(ValueError):
                self.analyze(damaged)

    def test_qemu_requires_exact_suite_and_workload_completion(self):
        original = fixture("qemu")
        for damaged in [original.replace("operations=198", "operations=594"),
                        original.replace(MODULE.TEST_PASS, ""),
                        original.replace(MODULE.SUITE_PASS, ""),
                        original.replace("mode=ipc", "mode=fixed", 1)]:
            with self.subTest(damaged=damaged[-100:]), self.assertRaises(ValueError):
                self.analyze(damaged, "qemu")

    def test_standalone_maintained_checker_and_one_exact_pass(self):
        original = fixture("standalone-simulation")
        cases = [original.replace(SIM_PASS, ""), original + SIM_PASS + "\n",
                 original.replace("CORE PASS", ""), original + "CORE PASS\n",
                 original.replace("BSG PASS", ""), original + "BSG PASS\n",
                 original.replace(MODULE.SIM_COMPLETE, ""), original + MODULE.SIM_COMPLETE + "\n"]
        for damaged in cases:
            with self.subTest(case=cases.index(damaged)), self.assertRaises(ValueError):
                self.analyze(damaged, "standalone-simulation")

    def test_exact_embedded_heartbeat_normalization_and_raw_provenance(self):
        clean = fixture("standalone-simulation")
        raw = clean.replace("samples=9000", "samples=90" + HEARTBEAT + "00", 1)
        result = self.analyze(raw, "standalone-simulation")
        self.assertEqual(result["normalization"]["removed_exact_host_heartbeat_records"], 1)
        self.assertEqual(result["source_sha256"], hashlib.sha256(raw.encode()).hexdigest())
        self.assertEqual(result["normalization"]["normalized_sha256"], hashlib.sha256(clean.encode()).hexdigest())
        self.assertEqual(result["payloads"][0]["slots"][0]["bootstrap_cycles"]["total"], 9000)

    def test_normalization_never_repairs_missing_rows_or_failure(self):
        clean = fixture("standalone-simulation")
        row = synthetic_rows("standalone-simulation")[0]
        cases = [clean.replace(row + "\n", HEARTBEAT),
                 clean + "ERROR: failure before " + HEARTBEAT,
                 clean + "CO" + HEARTBEAT + "RE FAIL\n",
                 clean.replace("samples=9000", "samples=90ps.cpp: Heartbeat - Retired 1 instructions...00", 1),
                 clean.replace("samples=9000", "samples=90ps.cpp: Heartbeat - Retired -1 instructions...\n00", 1)]
        for damaged in cases:
            with self.subTest(case=cases.index(damaged)), self.assertRaises(ValueError):
                self.analyze(damaged, "standalone-simulation")

    def test_standalone_gpio_exception_only_after_pass_and_expected_exit(self):
        clean = fixture("standalone-simulation")
        self.analyze(clean + GPIO, "standalone-simulation", simulator_exit_code=134)
        with self.assertRaises(ValueError):
            self.analyze(clean, "standalone-simulation", simulator_exit_code=134)
        with self.assertRaises(ValueError):
            self.analyze(GPIO + clean, "standalone-simulation", simulator_exit_code=134)
        with self.assertRaises(ValueError):
            self.analyze(fixture(), simulator_exit_code=134)

    def test_mixed_evidence_modes_are_rejected(self):
        with self.assertRaises(ValueError):
            self.analyze(fixture() + MODULE.SIM_COMPLETE + "\n")
        with self.assertRaises(ValueError):
            self.analyze(fixture("standalone-simulation")
                         + "SEL4_NETWORK_CLEANUP cycles=1 process=destroyed\n",
                         "standalone-simulation")


if __name__ == "__main__":
    unittest.main()
