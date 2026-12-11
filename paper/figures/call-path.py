"""Render the successful synchronous round trip on the measured seL4 configuration."""
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

output = Path(__file__).resolve().parent
fig, panels = plt.subplots(1, 2, figsize=(10.1, 3.05))
fig.subplots_adjust(left=.015, right=.985, bottom=.025, top=.94, wspace=.09)
ink = "#20313d"
for ax, title, actors, labels, color in (
    (panels[0], "Ordinary endpoint IPC", ("Caller", "seL4 kernel", "Server thread"),
     ("Call", "Resume receiver", "ReplyRecv", "Resume caller"), "#455d75"),
    (panels[1], "Protected RPC after binding", ("Caller", "Processor", "Service handler"),
     ("pcall", "Enter context 1", "preturn", "Resume context 0"), "#066c66"),
):
    ax.set(xlim=(-.35, 2.35), ylim=(-.15, 4.95))
    ax.axis("off")
    ax.text(1, 4.7, title, fontsize=14, weight="bold", color=ink, ha="center")
    for x, actor in enumerate(actors):
        ax.text(x, 4.0, actor, fontsize=10.5, weight="bold", ha="center", color=ink)
        ax.plot([x, x], [0.13, 3.8], color="#b9c3c8", lw=1, ls="--", zorder=0)
    for y, src, dst, label in zip((3.25, 2.43, 1.30, .48), (0, 1, 2, 1), (1, 2, 1, 0), labels):
        ax.annotate("", (dst, y), (src, y),
                    arrowprops=dict(arrowstyle="-|>", lw=2, color=color, shrinkA=0, shrinkB=0))
        ax.text((src + dst) / 2, y + .11, label, ha="center", fontsize=10, color=ink)
    ax.plot([2, 2], [1.3, 2.43], color=color, lw=4, solid_capstyle="butt")
    ax.text(1.95, 1.81, "Service work", ha="right", va="center", fontsize=9.5, color=color)
fig.savefig(output / "call-path.png", dpi=190, facecolor="white")
fig.savefig(output / "call-path.pdf", dpi=190, facecolor="white", metadata={"CreationDate": None})
