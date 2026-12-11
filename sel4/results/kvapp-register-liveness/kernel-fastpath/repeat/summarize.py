"""Report paired elapsed-cycle differences in the register-frame repeat experiment."""
import csv
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "kvapp-request-size"))
from summarize import read_boot, TOTAL

modes = (0, 1, 1, 0, 1, 0, 0, 1)
frames = [f"frame-{i}-{mode}" for i, mode in enumerate(modes)]
other = ("hybrid-ipc-a", "ordered-page-a", "ordered-page-b", "hybrid-ipc-b",
         "page-ipc-b", "page-late")
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "pair", "repeat_first", "ordinary_cycles", "repeat_cycles",
                 "extra_cycles_per_round_trip", "extra_percent"))
for filename in sys.argv[1:]:
    path = Path(filename)
    text = path.read_text().partition("RUNNER_EXIT=")[0]
    rows = TOTAL.findall(text)
    if ([p for p, _, _ in rows if p.startswith("frame-")] != frames
            or {c for _, c, _ in rows} != {"0xc847fc939ad9c437"}
            or "Test suite passed." not in text or "Test suite failed." in text):
        raise ValueError(f"invalid phases or output in {path}")
    counts = read_boot(path, (*frames, *other), first_ipc="page-ipc-a")
    for i in range(0, len(frames), 2):
        normal, repeat = (sum(counts[frames[j]].values())
                          for j in sorted((i, i + 1), key=lambda j: modes[j]))
        writer.writerow((path.stem, i // 2, modes[i], normal, repeat,
                         (repeat - normal) / 64, round(100 * (repeat / normal - 1), 4)))
