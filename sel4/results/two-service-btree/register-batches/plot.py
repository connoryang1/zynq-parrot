"""Draw within-pass FPGA throughput ratios, including binding transitions."""
import csv
from pathlib import Path
from statistics import median

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.ticker import FuncFormatter

folder = Path(__file__).resolve().parent
with (folder / "comparison.csv").open() as f:
    rows = list(csv.DictReader(f))
intervals = (4, 8, 16, 32)
fig, ax = plt.subplots(figsize=(6.3, 3.5), constrained_layout=True)
for batch, color, marker, offset in ((1, "#155c79", "o", -0.05), (4, "#a44720", "s", 0.05)):
    medians, lower, upper = [], [], []
    for n in intervals:
        ratios = [int(r["ipc_cycles"]) / int(r["protected_cycles"]) for r in rows
                  if int(r["interval"]) == n and int(r["batch"]) == batch]
        assert len(ratios) == 6
        m = median(ratios)
        medians.append(m)
        lower.append(m - min(ratios))
        upper.append(max(ratios) - m)
    ax.errorbar([i+offset for i in range(len(intervals))], medians, yerr=[lower, upper],
                color=color, marker=marker, capsize=4, label=f"{batch} key{'s' if batch > 1 else ''} per call")
ax.axhline(1, color="0.35", linestyle="--", linewidth=1)
ax.set_xticks(range(len(intervals)), intervals)
ax.set_xlabel("Consecutive lookups before changing worker")
ax.set_ylabel("Protected RPC throughput / IPC throughput")
ax.yaxis.set_major_formatter(FuncFormatter(lambda value, _: f"{value:g}×"))
ax.spines[["top", "right"]].set_visible(False)
ax.legend(frameon=False)
ax.set_ylim(bottom=0)
fig.savefig(folder / "service-batching.png", dpi=180)
fig.savefig(folder / "service-batching.pdf", metadata={"CreationDate": None, "ModDate": None})
