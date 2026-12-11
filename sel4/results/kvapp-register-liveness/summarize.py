"""Report the paired cost of eight explicit register saves per B+tree lookup."""
import re
import statistics
import sys
from pathlib import Path

pattern = re.compile(
    r"SEL4_RPC_KV_SAVE run=(\d+) registers=(\d+) cycles=(\d+) checksum=(0x[0-9a-f]+)"
)
for filename in sys.argv[1:]:
    transcript, marker, runner_status = Path(filename).read_text().partition("RUNNER_EXIT=")
    if not marker or not runner_status.startswith("0\n") or "BSG PASS" not in transcript or "CORE PASS" not in transcript:
        raise ValueError(f"Missing successful board verdict in {filename}")
    rows = pattern.findall(transcript)
    order = [0, 8, 8, 0, 8, 0, 0, 8]
    if ([int(row[0]) for row in rows] != list(range(8))
        or [int(row[1]) for row in rows] != order
        or len({row[3] for row in rows}) != 1):
        raise ValueError(f"Incomplete or inconsistent FPGA run in {filename}")
    costs = []
    overheads = []
    for pos in range(0, 8, 2):
        pair = {int(row[1]): int(row[2]) for row in rows[pos:pos + 2]}
        delta = pair[8] - pair[0]
        costs.append(delta / 288)
        overheads.append(100 * delta / pair[0])
    print(f"{filename} cycles/lookup {costs}, median {statistics.median(costs):.2f}; "
          f"median workload overhead {statistics.median(overheads):.2f}%")
