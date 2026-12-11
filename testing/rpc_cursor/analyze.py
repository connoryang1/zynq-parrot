"""Summarize accepted 136-key, two-EOF fixed/resume cursor guest timings."""
import re
import sys
from pathlib import Path
from statistics import median

def read_slots(path, identity, modes):
    text, marker, status = path.read_text().partition("RUNNER_EXIT=")
    if (not marker or not status.startswith("0\n")
            or not re.search(r"CORE(?:\[0\])? PASS.*BSG PASS", text, re.S)
            or re.search(r"CORE(?:\[0\])? FAIL|BSG.FAIL|FAILURES DETECTED", text)):
        raise ValueError("missing or contradictory completion verdict")
    if text.count(identity) != 1:
        raise ValueError("missing cursor workload identity")
    rows = [line for line in text.splitlines() if line.startswith("BP_RPC_THREAD_RAW ")]
    if len(rows) != 4:
        raise ValueError("incomplete mode sequence")
    for slot, (line, mode) in enumerate(zip(rows, modes)):
        r = dict(kv.split("=", 1) for kv in line.split()[1:])
        samples = [list(map(int, item.split(":"))) for item in r["samples"].split(",")]
        if ((int(r["slot"]), r["mode"], int(r["calls"]), int(r["bootstrap"]), int(r["recurring"]))
                != (slot, mode, 138, 0, 137) or len(samples) != 138
                or any(len(x) != 4 or min(x) <= 0 or x[0] != sum(x[1:]) for x in samples)
                or sum(x[0] for x in samples) != int(r["total_cycles"])):
            raise ValueError(f"inconsistent samples in slot {slot}")
        yield slot, mode, samples


if __name__ == "__main__":
    slots = read_slots(Path(sys.argv[1]), "BP_RPC_CURSOR_BENCH order=FIXED/RESUME/RESUME/FIXED keys=136 ",
                       ("fixed", "resume", "resume", "fixed"))
    for slot, mode, samples in slots:
        # The first key bootstraps the service. Report the next 135 valid keys
        # separately from the two EOF replies so the cheaper EOF path has no weight.
        valid = [x[0] for x in samples[1:136]]
        print(f"slot={slot} mode={mode} first={samples[0][0]} "
              f"recurring_keys=135 median={median(valid)} sum={sum(valid)} "
              f"eof={samples[136][0]},{samples[137][0]}")
