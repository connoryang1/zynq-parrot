"""Extract kernel counters only from complete, output-checked application phases."""
import csv
from pathlib import Path
import re
import sys

phase = re.compile(r"KV_COUNT_PHASE path=(\S+)")
counter = re.compile(r"KV_FASTPATH call=(\d+) call_fast=(\d+) reply_recv=(\d+) reply_fast=(\d+)")
result = re.compile(r"SEL4_RPC_KVAPP path=(\S+) requests=64 lookups=324 failures=0 "
                    r"checksum=0xc847fc939ad9c437 match=1 measured_total_cycles=\d+")
expected = ("in-process", "page-ipc-a", "hybrid-ipc-a", "ordered-page-a", "ordered-page-b",
            "hybrid-ipc-b", "page-ipc-b", "software", "hardware", "lean-final",
            "checked-words", "page-late")
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "phase", "call", "call_fast", "reply_recv", "reply_fast"))
for filename in sys.argv[1:]:
    path = Path(filename)
    text, marker, status = path.read_text().partition("RUNNER_EXIT=")
    if not (marker and status.startswith("0\n") and "Test suite passed." in text
            and "CORE PASS" in text and "BSG PASS" in text and "Test suite failed." not in text):
        raise ValueError(f"missing guest verdict in {path}")
    sections = phase.split(text)[1:]
    if tuple(sections[::2]) != expected:
        raise ValueError(f"missing or repeated phases in {path}")
    for name, section in zip(sections[::2], sections[1::2]):
        samples = counter.findall(section)
        if len(samples) != 1 or result.findall(section) != [name]:
            raise ValueError(f"counter or verified output missing from {name}")
        call, call_fast, reply, reply_fast = map(int, samples[0])
        if call_fast > call or reply_fast > reply:
            raise ValueError("fastpath completions exceed entries")
        writer.writerow((path.stem, name, call, call_fast, reply, reply_fast))
