"""Compare caller spills with a same-guest batched IPC baseline."""
import re
import statistics
import sys
from pathlib import Path

save_pattern = re.compile(
    r"SEL4_RPC_KV_SAVE run=(\d+) registers=(\d+) cycles=(\d+) checksum=(0x[0-9a-f]+)"
)
ipc_pattern = re.compile(
    r"SEL4_RPC_KVAPP path=batched-ipc requests=64 lookups=324 failures=0 "
    r"checksum=(0x[0-9a-f]+) match=1 measured_total_cycles=(\d+)"
)
measured_lookups = 288  # Excludes the 36 warmup lookups.
order = [0, 8, 8, 0, 8, 0, 0, 8]


def summarize(filename):
    transcript, marker, status = Path(filename).read_text().partition("RUNNER_EXIT=")
    if not (marker and status.startswith("0\n") and "BSG PASS" in transcript
            and "CORE PASS" in transcript):
        raise ValueError(f"Missing successful board verdict in {filename}")
    baselines = ipc_pattern.findall(transcript)
    rows = save_pattern.findall(transcript)
    if (len(baselines) != 1 or [int(row[0]) for row in rows] != list(range(8))
            or [int(row[1]) for row in rows] != order
            or any(row[3] != baselines[0][0] for row in rows)):
        raise ValueError(f"Incomplete or inconsistent FPGA run in {filename}")
    ipc = int(baselines[0][1])
    totals = {0: [], 8: []}
    overheads = []
    costs = []
    for pos in range(0, 8, 2):
        pair = {int(row[1]): int(row[2]) for row in rows[pos:pos + 2]}
        for registers, cycles in pair.items():
            totals[registers].append(cycles)
        delta = pair[8] - pair[0]
        costs.append(delta / measured_lookups)
        overheads.append(100 * delta / pair[0])
    median = statistics.median
    return (median(costs), median(overheads), ipc / median(totals[0]),
            ipc / median(totals[8]))


if __name__ == "__main__":
    print("guest,spill_cycles_per_lookup,spill_overhead_pct,no_spill_speedup,spill_speedup")
    boots = []
    for filename in sys.argv[1:]:
        row = summarize(filename)
        print(Path(filename).name, *(f"{v:.4f}" for v in row), sep=",")
        boots.append(row)
    if boots:
        print("median", *(f"{statistics.median(col):.4f}" for col in zip(*boots)), sep=",")
