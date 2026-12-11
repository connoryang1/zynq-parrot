"""Report per-boot ratios from the r3 batched multi-get guest transcript."""
import argparse
from pathlib import Path
import re


PATHS = {"in-process", "software", "hardware", "lean-final", "checked-words"}
ROW = re.compile(
    r"^SEL4_RPC_KVAPP path=(\S+) requests=64 lookups=324 failures=0 "
    r"checksum=0xc847fc939ad9c437 match=1 measured_total_cycles=(\d+)$"
)


def totals(log, additional_paths=(), *, first_ipc="batched-ipc"):
    rows = {}
    for line in log.splitlines():
        if line.startswith("SEL4_RPC_KVAPP "):
            match = ROW.fullmatch(line)
            if not match:
                raise ValueError(f"invalid result: {line}")
            name, cycles = match.groups()
            if rows.setdefault(name, int(cycles)) != int(cycles) or not int(cycles):
                raise ValueError(f"inconsistent or zero cycle count for {name}")
    if set(rows) != PATHS.union(additional_paths, (first_ipc,)):
        raise ValueError(f"unexpected result set: {sorted(rows)}")
    if not re.search(r"CORE(?:\[0\])? PASS.*?BSG PASS", log, re.S) or re.search(
        r"Test suite failed|CORE(?:\[0\])? FAIL|BSG FAIL", log
    ):
        raise ValueError("missing or contradictory completion verdict")
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", type=Path, nargs="+")
    for path in parser.parse_args().logs:
        rows = totals(path.read_text())
        for client in ("hardware", "checked-words", "lean-final"):
            print(f"{path.name} {client} cycles={rows[client]} "
                  f"scalar_ipc/client={rows['software'] / rows[client]:.3f} "
                  f"batched_ipc/client={rows['batched-ipc'] / rows[client]:.3f}")
