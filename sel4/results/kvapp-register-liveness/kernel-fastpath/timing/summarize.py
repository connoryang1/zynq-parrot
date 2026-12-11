"""Reconcile the kernel frame timers with completed IPCs in each checked application pass."""
import csv
import io
from pathlib import Path
import re
import subprocess
import sys

checker = Path(__file__).resolve().parent.parent / "counters/summarize.py"
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot","phase","calls","reply_recvs","store_cycles","load_cycles",
                 "back_to_back_reads","raw_frame_cycles_per_request"))
for arg in sys.argv[1:]:
    path = Path(arg)
    counts = subprocess.check_output([sys.executable, str(checker), arg], text=True)
    rows = list(csv.DictReader(io.StringIO(counts)))
    text = path.read_text().partition("RUNNER_EXIT=")[0]
    sections = re.split(r"KV_COUNT_PHASE path=(\S+)", text)[1:]
    for name, section, row in zip(sections[::2], sections[1::2], rows):
        times = re.findall(r"KV_FRAME_TIME stores=(\d+) loads=(\d+) adjacent=(\d+)", section)
        if name != row["phase"] or len(times) != 1:
            raise ValueError(f"invalid frame timing for {name}")
        stores, loads, adjacent = map(int, times[0])
        calls, replies = int(row["call_fast"]), int(row["reply_fast"])
        if (not adjacent or bool(stores) != bool(calls+replies) or bool(loads) != bool(calls+replies)):
            raise ValueError(f"timings disagree with fastpath counts for {name}")
        if name.startswith("hybrid-ipc") and (calls, replies) != (64,64):
            raise ValueError(f"timed ordinary IPC missed the fastpath in {name}")
        if name.startswith("ordered-page") and (calls or replies):
            raise ValueError(f"protected path unexpectedly entered IPC in {name}")
        writer.writerow((path.stem,name,calls,replies,stores,loads,adjacent,(stores+loads)/64))
