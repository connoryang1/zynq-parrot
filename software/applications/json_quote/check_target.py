"""Validate a complete target transcript and its measured route for each case."""
import argparse
from pathlib import Path
import re

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("log", type=Path)
parser.add_argument("--platform", choices=("qemu", "fpga"), required=True)
parser.add_argument("--r3-controls", action="store_true")
parser.add_argument("--trial", type=int, required=True)
parser.add_argument("--streams", type=int, choices=(1, 2, 32), default=1)
parser.add_argument("--offline-batches", action="store_true")
args = parser.parse_args()
if args.offline_batches and args.r3_controls:
    parser.error("offline-batches runs only the six normal application cases")
record_count = 64 * args.streams
text = args.log.read_text(errors="replace").replace("\r", "")
# In foreground mode the serialized board runner prints the full transcript,
# its exit status, then a tail of the same transcript. Count only the first.
runner = re.search(r"^RUNNER_EXIT=(\d+)$", text, re.MULTILINE)
if runner:
    assert runner.group(1) == "0", f"board runner exited {runner.group(1)}"
    text = text[:runner.start()]
fpga = args.platform == "fpga"
order = [0, 1, 5, 2, 4, 3] if fpga else [0, 1, 3, 2]
if not 0 <= args.trial < len(order):
    raise ValueError("Invalid trial index")
assert "All is well in the universe" in text
assert not re.search(r"(FAILURES DETECTED|CORE(?:\[\d+\])? FAIL|BSG FAIL|Test JSONQUOTE\d failed)", text)
if fpga:
    assert re.search(r"CORE(?:\[\d+\])? PASS", text) and "BSG PASS" in text
    assert re.search(r"Returning from ps_main with RC: 0", text)
def records(marker):
    for line in text.splitlines():
        if line.startswith(marker + " "):
            fields = dict(field.split("=", 1) for field in line.split()[1:])
            yield {key: int(value) for key, value in fields.items()}

summaries = list(records("JSON_QUOTE"))
assert [r["pos"] for r in summaries] == list(range(len(order)))
intervals = list(records("JSON_QUOTE_INTERVAL"))
assert all(0 <= r["pos"] < len(order) for r in intervals)
for pos, row in enumerate(summaries):
    condition = (order[pos] + args.trial) % len(order)
    mode = condition // 2
    batches = (16, 64) if args.offline_batches else (1, 16)
    batch = batches[condition % 2]
    calls = record_count // batch
    assert (row["mode"], row["batch"], row["requests"], row["calls"]) == (mode, batch, record_count, calls)
    assert row["software"] == (calls + 2 if mode == 1 else 0)
    assert row["hardware"] == (calls + 2 if mode == 2 else 0)
    assert (row["in"], row["out"], row["digest"]) == (384 * args.streams, 512 * args.streams, 14352273844991147341)
    samples = [r for r in intervals if r["pos"] == pos]
    assert [r["call"] for r in samples] == list(range(calls))
    assert all(r["cycles"] > 0 for r in samples)
    assert sum(r["cycles"] for r in samples) <= row["run"]
    assert sum(row[k] for k in ("setup", "init", "run", "fini", "cleanup")) <= row["body"]
if args.r3_controls:
    assert fpga
    causes = [r["cause"] for r in records("JSON_QUOTE_KERNEL_FAULT")]
    assert causes == [2, 10], f"Unexpected authenticated synchronous/budget causes: {causes}"
    control_lines = [line for line in text.splitlines() if line.startswith("JSON_QUOTE_CONTROL ")]
    assert len(control_lines) == 2
    for line, kind in zip(control_lines, ("sync", "budget")):
        fields = dict(item.split("=", 1) for item in line.split()[1:])
        assert fields == dict(kind=kind, bad_binding="denied", completion="server_fault",
                              retry="revoked", recovered="14352273844991147341", quotes="64",
                              software="0", hardware="130")
print(f"PASS {args.platform} trial {args.trial}: {len(order)} routes/profiles, "
      f"{record_count * len(order)} verified quotes and {len(intervals)} timing brackets")
