"""Report paired RPC binding-renewal results within a completed guest boot."""
from argparse import ArgumentParser
from pathlib import Path
import re

from summarize_kv_batch import totals

INTERVALS = (0, 64, 32, 16, 8, 4, 1)
ROW = re.compile(r"pass=(\d+) interval=(\d+) rebinds=(\d+) "
                 r"cycles=(\d+) checksum=0xc847fc939ad9c437")


def report(path, four_key=False, copied=False, shared_page=False):
    log = path.read_text()
    prefix = "SEL4_RPC_KV_BATCH_LEASE " if copied or shared_page else "SEL4_RPC_KV_LEASE "
    if four_key or copied or shared_page:
        first_ipc = "mailbox-ipc-a" if shared_page else "batched-ipc"
        last_ipc = "mailbox-ipc-b" if shared_page else "batched-ipc-b"
        paths = ["chunk4-ipc-a", "chunk4-ipc-b", last_ipc]
        if copied or shared_page:
            paths.extend(("copied-chunk4", "ordered-copied-a", "ordered-copied-b"))
        rows = totals(log, paths, first_ipc=first_ipc)
        a, b = (first_ipc, last_ipc) if shared_page else ("chunk4-ipc-a", "chunk4-ipc-b")
        ipc = (rows[a] + rows[b]) / 2
        baseline = "shared_page_ipc_cycles" if shared_page else "four_key_ipc_cycles"
    else:
        ipc = totals(log)["batched-ipc"]
        baseline = "batched_ipc_cycles"
    # The host runner echoes a transcript tail after printing its status.
    first = log.split("RUNNER_EXIT=", 1)[0]
    rows = [line for line in first.splitlines() if line.startswith(prefix)]
    expected = [(p, n) for p, order in enumerate((INTERVALS, INTERVALS[::-1])) for n in order]
    if len(rows) != len(expected):
        raise ValueError(f"expected 14 sweep rows, got {len(rows)}")
    print(f"pass,requests_per_renewal,renewals,total_rpc_cycles,{baseline},ipc_over_rpc")
    for line, key in zip(rows, expected):
        match = ROW.fullmatch(line[len(prefix):])
        if not match:
            raise ValueError(f"invalid row: {line}")
        direction, interval, renewals, cycles = map(int, match.groups())
        if (direction, interval) != key or renewals != (64 // interval if interval else 0) or cycles <= 0:
            raise ValueError(f"unexpected measurement: {line}")
        print(f"{direction},{interval},{renewals},{cycles},{ipc},{ipc / cycles:.5f}")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--four-key", action="store_true",
                        help="compare against the mean of two four-key IPC passes")
    parser.add_argument("--copied", action="store_true",
                        help="validate the copied-message renewal sweep against four-key IPC")
    parser.add_argument("--shared-page", action="store_true",
                        help="validate copied-message renewals against one-round-trip IPC")
    args = parser.parse_args()
    report(args.log, args.four_key, args.copied, args.shared_page)
