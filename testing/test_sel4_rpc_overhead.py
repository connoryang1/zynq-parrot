"""Guard against accepting contaminated timing evidence during overhead analysis."""

import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "rpc_overhead", ROOT / "scripts/sel4/analyze_rpc_overhead.py")
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)
EVIDENCE = ROOT / "sel4/results/sel4test-rpc-lifecycle-fpga.log"


class OverheadEvidenceTest(unittest.TestCase):
    def test_accepted_snapshot_is_reproducible(self):
        import json
        retained = json.loads((ROOT / "sel4/results/sel4-integration-overhead.json")
                              .read_text())
        self.assertEqual(MODULE.analyze(EVIDENCE), retained)

    def test_incomplete_or_contaminated_run_cannot_produce_ratios(self):
        data = EVIDENCE.read_text()
        variants = [
            data.replace("Test SEL4IPCRPC0002 passed", ""),
            data + "\nTest SEL4IPCRPC0002 passed\n",
            data + "\nTest SEL4IPCRPC0002 failed\n",
            data.replace("path=hardware samples=64", "path=hardware samples=63"),
            data.replace("path=software calls=256", "path=software calls=255"),
        ]
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "invalid.log"
            for variant in variants:
                with self.subTest(variant=variants.index(variant)):
                    log.write_text(variant)
                    with self.assertRaises(subprocess.CalledProcessError):
                        MODULE.analyze(log)


if __name__ == "__main__":
    unittest.main()
