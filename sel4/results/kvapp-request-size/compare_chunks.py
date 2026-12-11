"""Compare register-sized chunks and whole-request IPC in counterbalanced order."""
import csv
import sys
from pathlib import Path
from statistics import mean

from summarize import read_boot

whole = ("batched-ipc", "batched-ipc-b")
chunk = ("chunk4-ipc-a", "chunk4-ipc-b")
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(["guest", "keys", "whole_cycles", "chunk4_cycles", "checked_cycles",
                 "chunk4_over_whole", "faster_ipc_over_checked", "generic_cycles",
                 "chunk4_over_generic"])
for name in sys.argv[1:]:
    path = Path(name)
    data = read_boot(path, additional_paths=(whole[1], *chunk))
    for label, keys in [(str(k), [k]) for k in range(1, 9)] + [
            ("1-4", range(1, 5)), ("5-8", range(5, 9)), ("all", range(1, 9))]:
        def cycles(backend):
            return sum(data[backend][k] for k in keys)

        w = mean(cycles(p) for p in whole)
        c = mean(cycles(p) for p in chunk)
        h = cycles("checked-words")
        writer.writerow([path.name, label, w, c, h, f"{c / w:.5f}", f"{min(w, c) / h:.5f}",
                         cycles("hardware"), f"{c / cycles('hardware'):.5f}"])
