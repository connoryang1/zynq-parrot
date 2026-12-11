"""Plot the warm complete-operation overhead over the same direct handler."""
import csv
import io
import subprocess
from pathlib import Path
from statistics import median

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.ticker import PercentFormatter

out = Path(__file__).resolve().parent
revision = "826c309fd4c44fb561a2fdac3a10b846d0993a22"
source = "software/results/alignment/runtime-premium/paired.csv"
raw = subprocess.check_output(["git", "show", f"{revision}:{source}"], cwd=out, text=True)
labels = {
    "json/config": "jsmn · config",
    "lz4/log": "LZ4 · log",
    "lz4/binary": "LZ4 · binary",
    "blake2/one-shot": "BLAKE2s · one call",
    "blake2/stream": "BLAKE2s · four calls",
    "zlib/log": "zlib · log",
    "zlib/binary": "zlib · binary",
}
sizes = (64, 512, 3072)
observations = {}
for row in csv.DictReader(io.StringIO(raw)):
    case, size = row["case"].rsplit("-", 1)
    key = case, int(size), int(row["trial"])
    handler, runtime, protected = (int(row[k]) for k in ("handler", "direct_runtime", "protected_mailbox"))
    if key in observations or not 0 < handler <= runtime <= protected:
        raise ValueError(row)
    observations[key] = (100 * (runtime - handler) / handler, 100 * (protected - handler) / handler)
expected = {(case, size, trial) for case in labels for size in sizes for trial in range(3)}
if expected != observations.keys():
    raise ValueError("Incomplete or unexpected library cases")

fig, axes = plt.subplots(1, 3, figsize=(10.2, 3.5), sharex=True, sharey=True)
for ax, size, title in zip(axes, sizes, ("64 B", "512 B", "3 KiB")):
    for index, case in enumerate(labels):
        samples = [observations[case, size, i] for i in range(3)]
        runtime, total = map(median, zip(*samples))
        ax.barh(index, runtime, color="#33738b", label="In-domain runtime" if index == 0 else None)
        ax.barh(index, total - runtime, left=runtime, color="#e6a453",
                label="Additional cost on protected path" if index == 0 else None)
        ax.text(total + 4, index, f"{total:.0f}%", va="center", fontsize=8)
    ax.set_title(title)
    ax.set_xlim(0, 325)
    ax.set_xticks((0, 100, 200, 300))
    ax.xaxis.set_major_formatter(PercentFormatter(decimals=0))
    ax.set_axisbelow(True)
    ax.grid(axis="x", alpha=.25)
    ax.tick_params(length=0)
    for spine in ax.spines.values():
        spine.set_visible(False)
axes[0].set_yticks(range(len(labels)), list(labels.values()))
axes[0].invert_yaxis()
fig.legend(*axes[0].get_legend_handles_labels(), loc="lower center", ncol=2, frameon=False)
fig.supxlabel("Extra cycles over calling the same handler directly", y=.14, fontsize=10)
fig.subplots_adjust(left=.155, right=.99, bottom=.28, top=.89, wspace=.12)
fig.savefig(out / "library-overhead.png", dpi=180)
fig.savefig(out / "library-overhead.pdf", metadata={"CreationDate": None})
