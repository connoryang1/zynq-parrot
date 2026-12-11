"""Report paired RPC binding-renewal results within a completed guest boot."""
from argparse import ArgumentParser
from pathlib import Path
import re

from summarize_kv_batch import totals

INTERVALS = (0, 64, 32, 16, 8, 4, 1)
ROW = re.compile(r"SEL4_RPC_KV_LEASE pass=(\d+) interval=(\d+) rebinds=(\d+) "
                 r"cycles=(\d+) checksum=0xc847fc939ad9c437")


def report(path):
    log = path.read_text()
    ipc = totals(log)["batched-ipc"]
    # The host runner echoes a transcript tail after printing its status.
    first = log.split("RUNNER_EXIT=", 1)[0]
    rows = [line for line in first.splitlines() if line.startswith("SEL4_RPC_KV_LEASE ")]
    expected = [(p, n) for p, order in enumerate((INTERVALS, INTERVALS[::-1])) for n in order]
    if len(rows) != len(expected):
        raise ValueError(f"expected 14 sweep rows, got {len(rows)}")
    print("pass,requests_per_renewal,renewals,total_rpc_cycles,batched_ipc_cycles,ipc_over_rpc")
    for line, key in zip(rows, expected):
        match = ROW.fullmatch(line)
        if not match:
            raise ValueError(f"invalid row: {line}")
        direction, interval, renewals, cycles = map(int, match.groups())
        if (direction, interval) != key or renewals != (64 // interval if interval else 0) or cycles <= 0:
            raise ValueError(f"unexpected measurement: {line}")
        print(f"{direction},{interval},{renewals},{cycles},{ipc},{ipc / cycles:.5f}")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    report(parser.parse_args().log)
