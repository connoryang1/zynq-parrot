"""Check matched-page renewal transcripts and compare each pass with ordinary IPC."""
import csv
from pathlib import Path
import re
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[4]))
from summarize import read_boot, TOTAL

intervals = (0, 64, 32, 22, 16, 13, 11, 10, 8, 4, 1)
phases = ("page-ipc-a", "hybrid-ipc-a", "ordered-page-a", "ordered-page-b",
          "hybrid-ipc-b", "page-ipc-b")
pattern = re.compile(r"SEL4_RPC_PAGE_LEASE pass=(\d+) interval=(\d+) rebinds=(\d+) cycles=(\d+) checksum=0xc847fc939ad9c437")
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "pass", "interval", "renewals", "rpc_cycles", "ipc_cycles", "ipc_over_rpc"))
for arg in sys.argv[1:]:
    path = Path(arg)
    data = read_boot(path, (*phases[1:], "page-late"), first_ipc=phases[0])
    transcript = path.read_text().partition("RUNNER_EXIT=")[0]
    totals = TOTAL.findall(transcript)
    if ([p for p, _, _ in totals if p in phases] != list(phases)
            or {c for _, c, _ in totals} != {"0xc847fc939ad9c437"}
            or "Test suite passed." not in transcript or "Test suite failed." in transcript):
        raise ValueError(f"invalid controls or suite verdict in {path}")
    ordinary = min((sum(data[a].values()) + sum(data[b].values())) / 2
                   for a, b in ((phases[0], phases[-1]), (phases[1], phases[-2])))
    lines = [line for line in transcript.splitlines() if line.startswith("SEL4_RPC_PAGE_LEASE")]
    expected = [(p, n) for p, order in enumerate((intervals, intervals[::-1])) for n in order]
    if len(lines) != len(expected):
        raise ValueError(f"incomplete sweep in {path}")
    for line, key in zip(lines, expected):
        match = pattern.fullmatch(line)
        if not match:
            raise ValueError(line)
        direction, interval, renewals, cycles = map(int, match.groups())
        if ((direction, interval) != key or cycles <= 0
                or renewals != ((64 + interval - 1) // interval if interval else 0)):
            raise ValueError(line)
        writer.writerow((path.stem, direction, interval, renewals, cycles, ordinary,
                         f"{ordinary/cycles:.6f}"))
