"""Plot paired changes in measured release-to-reply latency on the FPGA."""
import csv
from pathlib import Path
from statistics import median

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.ticker import PercentFormatter

output = Path(__file__).resolve().parent
records = output.parents[1] / "sel4/results"
conditions = {}
with (records / "paper-rpc-comparison/independent-clients/paced/latency.csv").open() as source:
    for row in csv.DictReader(source):
        if row["path"] == "direct":
            continue
        label = {"12000": "JSON · lower rate", "4500": "JSON · higher rate"}[row["gap_cycles"]]
        key = (int(row["boot"]), row["path"])
        conditions.setdefault(label, {})[key] = (int(row["p50_cycles"]), int(row["p99_cycles"]))
with (records / "network-packet-costs/bursts/arrivals/fpga/results.csv").open() as source:
    for row in csv.DictReader(source):
        label = f"UDP · Jan {row['day']}"
        key = (int(row["boot"]), {"ipc": "ipc", "fixed": "protected"}[row["mode"]])
        conditions.setdefault(label, {})[key] = (float(row["fpga_median_ms"]), float(row["fpga_p99_ms"]))

labels = ["JSON · lower rate", "JSON · higher rate", "UDP · Jan 1", "UDP · Jan 2", "UDP · Jan 3"]
fig, ax = plt.subplots(figsize=(7.4, 3.2))
for i, label in enumerate(labels):
    rows = conditions[label]
    boots = range(6) if label.startswith("JSON") else range(1, 4)
    assert set(rows) == {(boot, path) for boot in boots for path in ("ipc", "protected")}
    for metric, (name, color, marker, offset) in enumerate((
            ("Median reply", "#286779", "o", -0.15), ("99th-percentile reply", "#94470d", "D", 0.15))):
        savings = [100 * (1 - rows[boot, "protected"][metric] / rows[boot, "ipc"][metric]) for boot in boots]
        middle = median(savings)
        ax.errorbar(middle, i + offset, xerr=[[middle - min(savings)], [max(savings) - middle]],
                    color=color, fmt=marker, capsize=3, markersize=5, linewidth=1.3,
                    label=name if i == 0 else None)
ax.set_yticks(range(len(labels)), labels)
ax.set_ylim(4.55, -0.55)
ax.set_xlim(0, 45)
ax.xaxis.set_major_formatter(PercentFormatter(decimals=0))
ax.set_xlabel("Reduction in reply latency relative to ordinary seL4 IPC")
ax.grid(axis="x", alpha=0.25)
ax.set_axisbelow(True)
ax.spines[["top", "right", "left"]].set_visible(False)
ax.tick_params(axis="y", length=0)
fig.legend(loc="upper center", ncol=2, frameon=False)
fig.subplots_adjust(left=0.22, right=0.98, top=0.84, bottom=0.18)
fig.savefig(output / "paced-latency.png", dpi=180)
fig.savefig(output / "paced-latency.pdf", metadata={"CreationDate": None})
