"""Render application cycle savings against the matched ordinary seL4 IPC path."""
import csv
import io
import subprocess
from collections import defaultdict
from pathlib import Path
from statistics import median

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.ticker import MultipleLocator

out = Path(__file__).resolve().parent
repo = out.parents[1]
results = repo / "sel4/results"
parser_revision = "62d2ac89978895532fa8274474f78a96fefffcfa"
data = defaultdict(dict)


def record(panel, setting, boot, ipc, rpc):
    group = data[panel, setting]
    if boot in group or min(ipc, rpc) <= 0:
        raise ValueError((panel, setting, boot))
    group[boot] = 100 * (ipc - rpc) / ipc


source = f"{parser_revision}:software/results/event-report/distinct-days/worker-reuse/fpga.csv"
raw = subprocess.check_output(["git", "show", source], cwd=repo, text=True)
by_boot = defaultdict(dict)
for row in csv.DictReader(io.StringIO(raw)):
    workers = int(row["workers"])
    if workers not in (1, 8) or int(row["parser_calls"]) != 256:
        raise ValueError(row)
    modes = by_boot[8 // workers, row["rotation"]]
    if row["transport"] in modes:
        raise ValueError(row)
    modes[row["transport"]] = int(row["lifetime_cycles"])
for (reports, boot), modes in by_boot.items():
    record("parser", reports, boot, modes["ipc"], modes["protected"])

index = results / "two-service-btree/register-batches/reuse-model/measured.csv"
by_schedule = defaultdict(list)
with index.open() as stream:
    for row in csv.DictReader(stream):
        if row["batch"] == "4":
            by_schedule[int(row["calls_per_binding"]), row["boot"]].append(row)
for (calls, boot), rows in by_schedule.items():
    if sorted(r["pass"] for r in rows) != ["0", "1"]:
        raise ValueError((calls, boot))
    record("index", calls, boot, sum(int(r["ipc_cycles"]) for r in rows),
           sum(int(r["protected_cycles"]) for r in rows))

with (results / "network-packet-costs/bursts/reuse/cycles.csv").open() as stream:
    for row in csv.DictReader(stream):
        record("udp", int(row["calls_per_binding"]), row["boot"],
               int(row["ipc_elapsed"]), int(row["protected_elapsed"]))

panels = [
    ("parser", "GeoJSON parser", "Reports per worker", [1, 8], 6),
    ("index", "Alternating B+tree services", "Calls per binding", [6, 7, 8, 9], 3),
    ("udp", "UDP echo", "Calls per binding", [2, 8, 16], 3),
]
fig, axes = plt.subplots(1, 3, figsize=(9, 3.15), sharey=True, layout="constrained")
with (out / "service-reuse.csv").open("w") as stream:
    writer = csv.writer(stream, lineterminator="\n")
    writer.writerow(("workload", "setting", "boot", "cycle_reduction_percent"))
    for ax, (key, title, xlabel, settings, boots) in zip(axes, panels):
        for x, setting in enumerate(settings):
            group = data[key, setting]
            if len(group) != boots:
                raise ValueError((key, setting, group))
            for boot, value in sorted(group.items()):
                writer.writerow((key, setting, boot, f"{value:.6f}"))
            lo, mid, hi = min(group.values()), median(group.values()), max(group.values())
            ax.errorbar(x, mid, yerr=[[mid-lo], [hi-mid]], fmt="o", capsize=4,
                        color="#174d65", markerfacecolor="#247a88", markersize=6)
            label = "≈0%" if abs(mid) < 0.05 else f"{mid:+.1f}%"
            ax.annotate(label, (x, hi), xytext=(0, 7),
                        textcoords="offset points", ha="center", fontsize=9)
        ax.set(title=title, xlabel=xlabel, xticks=range(len(settings)),
               xticklabels=settings, xlim=(-0.55, len(settings)-0.45), ylim=(-10, 14))
        ax.yaxis.set_major_locator(MultipleLocator(5))
        ax.axhline(0, color="#414141", linewidth=1)
        ax.grid(axis="y", color="#dddddd", linewidth=0.6)
        ax.set_axisbelow(True)
        ax.spines[["top", "right"]].set_visible(False)
axes[0].set_ylabel("Cycles saved vs. ordinary IPC (%)")
fig.savefig(out / "service-reuse.png", dpi=200)
fig.savefig(out / "service-reuse.pdf", dpi=200, metadata={"CreationDate": None})
