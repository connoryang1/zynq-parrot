"""Reconstruct scheduled arrival to verified completion for each quote."""
import argparse
import csv
import gzip
from pathlib import Path
import sys
from statistics import median

order = (0, 1, 5, 2, 4, 3)
out = csv.writer(sys.stdout, lineterminator="\n")
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--directory", type=Path, default=Path(__file__).resolve().parent,
                    help="directory containing the six paced FPGA transcripts")
reports = parser.add_mutually_exclusive_group()
reports.add_argument("--sessions", action="store_true", help="compare IPC and protected latency per session")
reports.add_argument("--backlog", action="store_true", help="split response time at the previous batch completion")
args = parser.parse_args()
per_session = args.sessions
if args.backlog:
    out.writerow(("boot", "gap_cycles", "ipc_mean_response", "protected_mean_response",
                  "ipc_mean_behind_previous", "protected_mean_behind_previous",
                  "mean_cycles_saved_behind_previous", "mean_cycles_saved_after_previous"))
elif per_session:
    out.writerow(("boot", "gap_cycles", "session", "ipc_p50", "protected_p50", "ipc_p95", "protected_p95"))
else:
    out.writerow(("boot", "path", "gap_cycles", "calls", "requests_per_call", "p50_cycles", "p99_cycles"))
observations = {}
for boot in range(6):
    with gzip.open(args.directory / f"rotation{boot}.log.gz", "rt") as stream:
        text, marker, status = stream.read().partition("RUNNER_EXIT=")
    assert marker and status.startswith("0\n")
    assert all(v in text for v in ("Test suite passed.", "CORE PASS", "BSG PASS"))
    assert "BSG FAIL" not in text
    sessions = {}
    backlog = {}
    position = first = 0
    batches = []
    for line in text.splitlines():
        if line.startswith("QUOTE_COMPLETION "):
            fields = dict(word.split("=") for word in line.split()[1:])
            assert int(fields["first"]) == first
            for encoded in fields["groups"].split(","):
                width, end = map(int, encoded.split("/"))
                assert 1 <= width <= 16 and first + width <= 2048
                assert not batches or end > batches[-1][1]
                batches.append((width, end))
                first += width
        elif line.startswith("JSON_QUOTE "):
            fields = dict(word.split("=") for word in line.split()[1:])
            row = {key: int(value) for key, value in fields.items()}
            condition = (order[position] + boot) % 6
            mode, gap = condition // 2, (12000, 4500)[condition % 2]
            assert (row["pos"], row["mode"], row["gap"]) == (position, mode, gap)
            assert row["digest"] == 1453165385624479374
            assert row["requests"] == first == 2048 and row["calls"] == len(batches)
            assert (row["in"], row["out"]) == (32 * 384, 32 * 512)
            assert row["software"] == (len(batches) + 2 if mode == 1 else 0)
            assert row["hardware"] == (len(batches) + 2 if mode == 2 else 0)
            elapsed = []
            previous_end = wait_total = 0
            for width, end in batches:
                packet = len(elapsed)
                for i in range(packet, packet + width):
                    arrival = i * gap
                    elapsed.append(end - arrival)
                    wait_total += max(0, previous_end - arrival)
                previous_end = end
            backlog[mode, gap] = (sum(elapsed), wait_total)
            assert min(elapsed) > 0 and batches[-1][1] <= row["run"] <= row["body"]
            if per_session and mode in (1, 2):
                for lane in range(32):
                    samples = sorted(elapsed[lane::32])
                    assert len(samples) == 64
                    sessions[mode, gap, lane] = (samples[31], samples[60])
            elapsed.sort()
            if not (per_session or args.backlog):
                out.writerow((boot, ("direct", "ipc", "protected")[mode], gap, len(batches),
                          f"{2048/len(batches):.3f}", elapsed[1023], elapsed[2027]))
            observations[boot, mode, gap] = elapsed[2027]
            position += 1
            first = 0
            batches.clear()
    assert position == 6 and not batches
    if args.backlog:
        for gap in (12000, 4500):
            ipc_time, ipc_wait = backlog[1, gap]
            rpc_time, rpc_wait = backlog[2, gap]
            saved_wait = ipc_wait - rpc_wait
            remainder = (ipc_time - ipc_wait) - (rpc_time - rpc_wait)
            assert 0 <= ipc_wait <= ipc_time and 0 <= rpc_wait <= rpc_time
            sums = (ipc_time, rpc_time, ipc_wait, rpc_wait, saved_wait, remainder)
            out.writerow((boot, gap, *(f"{value / 2048:.3f}" for value in sums)))
    if per_session:
        for gap in (12000, 4500):
            for lane in range(32):
                ipc = sessions[1, gap, lane]
                rpc = sessions[2, gap, lane]
                out.writerow((boot, gap, lane, ipc[0], rpc[0], ipc[1], rpc[1]))

for gap in (12000, 4500):
    savings = [100 * (1 - observations[boot, 2, gap] / observations[boot, 1, gap])
               for boot in range(6)]
    print(f"{gap} cycles between arrivals: median paired p99 reduction {median(savings):.2f}% "
          f"(range {min(savings):.2f}% to {max(savings):.2f}%)", file=sys.stderr)
