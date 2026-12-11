"""Reconstruct per-packet arrival-to-verified-echo times from the FPGA batch records."""
import csv
import gzip
import re
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent))
from queued import batches_ns, service_times
from latency import percentiles

source = (here / "schedule.h").read_text().split("= {", 1)[1]
schedules = [list(map(int, re.findall(r"\d+", block))) for block in re.findall(r"\{([^{}]*)\}", source)]
assert len(schedules) == 3 and all(len(s) == 256 and s[0] == 0 and s == sorted(s) for s in schedules)
costs = service_times(here.parents[1])
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("boot", "day", "mode", "packets", "sixteen_packet_percent", "model_median_ms",
              "fpga_median_ms", "model_p99_ms", "fpga_p99_ms"))
for boot in range(1, 4):
    with gzip.open(here / f"pace{boot}.log.gz", "rt") as infile:
        transcript, mark, status = infile.read().partition("RUNNER_EXIT=")
    if not (mark and status.startswith("0\n") and all(v in transcript for v in (
            "Test suite passed.", "CORE PASS", "BSG PASS", "paced=1,4,16 operations=3072",
            "checksums=verified payload=verified sequence=verified", "process=destroyed"))
            and "Test suite failed" not in transcript):
        raise ValueError(f"Invalid verdict on boot {boot}")
    rows = [dict(item.split("=") for item in line.split()[1:]) for line in transcript.splitlines()
            if line.startswith("PACED ")]
    if len(rows) != 12:
        raise ValueError(f"Expected 12 timed passes on boot {boot}")
    for day, due in enumerate(schedules):
        modes = ("ipc", "fixed", "fixed", "ipc")
        elapsed = {m: [] for m in modes}
        wide = dict.fromkeys(modes, 0)
        for slot, mode in enumerate(modes):
            row = rows[4 * day + slot]
            assert (int(row["case"]), int(row["slot"]), row["mode"]) == (day, slot, mode)
            assert all((int(row[k]) > 0) == (mode == "fixed") for k in ("bind", "unbind"))
            groups = row["samples"].split(",")
            assert len(groups) == int(row["calls"])
            first = last_end = 0
            for group in groups:
                width, start, end = map(int, group.split(":"))
                assert last_end <= start < end and start >= due[first]
                expected = max(w for w in (1, 4, 16)
                               if first + w <= 256 and due[first + w - 1] <= start)
                assert width == expected
                elapsed[mode].extend((end - t) * 80 for t in due[first:first + width])
                if width == 16:
                    wide[mode] += width
                first += width
                last_end = end
            assert first == 256
        for mode, values in elapsed.items():
            modeled = [end - t for _, end, arrivals in batches_ns([t * 80 for t in due], costs[mode])
                       for t in arrivals]
            model50, model99 = percentiles(modeled)
            fpga50, fpga99 = percentiles(values)
            assert len(values) == 512
            out.writerow((boot, day + 1, mode, len(values), 100 * wide[mode] / len(values),
                          *(f"{v:.6f}" for v in (model50, fpga50, model99, fpga99))))
