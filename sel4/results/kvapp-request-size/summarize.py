"""Validate each size bucket against the guest totals and print per-boot ratios."""
import csv
import re
import sys
from pathlib import Path

SIZE = re.compile(r"SEL4_RPC_KV_SIZE path=(\S+) keys=(\d+) requests=(\d+) cycles=(\d+)")
TOTAL = re.compile(
    r"SEL4_RPC_KVAPP path=(\S+) requests=64 lookups=324 failures=0 "
    r"checksum=(0x[0-9a-f]+) match=1 measured_total_cycles=(\d+)"
)


def read_boot(path, additional_paths=(), *, first_ipc="batched-ipc"):
    transcript, marker, status = path.read_text().partition("RUNNER_EXIT=")
    if not (marker and status.startswith("0\n") and "CORE PASS" in transcript
            and "BSG PASS" in transcript):
        raise ValueError(f"Missing guest verdict in {path}")
    totals = TOTAL.findall(transcript)
    paths = {first_ipc, "checked-words", "lean-final", "in-process", "software", "hardware"}
    paths.update(additional_paths)
    if (len(totals) != len(paths) or {p for p, _, _ in totals} != paths
            or len({checksum for _, checksum, _ in totals}) != 1):
        raise ValueError(f"Missing or inconsistent application totals in {path}")
    data = {p: {} for p in paths}
    for backend, keys, requests, cycles in SIZE.findall(transcript):
        key = int(keys)
        if int(requests) != 8 or key in data[backend] or int(cycles) <= 0:
            raise ValueError(f"Invalid {backend} bucket for {keys} keys in {path}")
        data[backend][key] = int(cycles)
    for backend, _, total in totals:
        buckets = data[backend]
        if set(buckets) != set(range(1, 9)) or sum(buckets.values()) != int(total):
            raise ValueError(f"Size buckets disagree with {backend} total in {path}")
    return data


if __name__ == "__main__":
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["guest", "keys", "requests", "ipc_cycles", "checked_cycles",
                     "specialized_cycles", "ipc_over_checked", "ipc_over_specialized"])
    for filename in sys.argv[1:]:
        path = Path(filename)
        data = read_boot(path)
        for key in range(1, 9):
            ipc, checked, specialized = (data[p][key] for p in
                                         ("batched-ipc", "checked-words", "lean-final"))
            writer.writerow([path.name, key, 8, ipc, checked, specialized,
                             f"{ipc / checked:.4f}", f"{ipc / specialized:.4f}"])
