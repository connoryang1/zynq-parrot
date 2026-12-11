"""Render application-level results using cycles paired in the same board trial."""
import csv
import gzip
import io
import json
from pathlib import Path
from statistics import median
import subprocess

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.ticker import FuncFormatter

here = Path(__file__).resolve().parent
lib = "88b940a0e691c78b5e5a36b2acd486fcdee426d6"
sel4 = "2de5db886bc0db349ebffd090f32d8c9eb05a7a4"
groups = {}


def source(rev, path):
    return subprocess.check_output(["git", "show", f"{rev}:{path}"], cwd=here)


def table(rev, path):
    return list(csv.DictReader(io.StringIO(source(rev, path).decode())))


def pair(label, trial, ipc, rpc, rev, path):
    assert ipc > 0 and rpc > 0
    groups.setdefault(label, []).append((trial, ipc, rpc, rev, path))


for batch, label in ((1, "Dependent quotes · one record/call"), (64, "Offline quotes · 64 records/call")):
    for trial in range(6):
        name = (f"worker-lifetimes/life-32-order{trial}.log.gz" if batch == 1 else
                f"offline-batches/offline64-order{trial}.log.gz")
        path = "software/results/json-quote/" + name
        log = gzip.decompress(source(lib, path)).decode().replace("\r", "")
        main, marker, status = log.partition("RUNNER_EXIT=")
        assert marker and status.startswith("0\n") and "BSG PASS" in main
        rows = [dict(i.split("=") for i in line.split()[1:])
                for line in main.splitlines() if line.startswith("JSON_QUOTE ")]
        rows = [r for r in rows if int(r["batch"]) == batch]
        assert len(rows) == 3 and all(int(r["requests"]) == 2048 for r in rows)
        modes = {r["mode"]: int(r["body"]) for r in rows}
        pair(label, trial, modes["1"], modes["2"], lib, path)

for reports, subdir in ((1, ""), (8, "eight-reports/")):
    path = f"software/results/event-report/{subdir}fpga.csv"
    events = table(lib, path)
    for batch in (1, 2):
        label = f"GeoJSON · {reports} report{'s' if reports > 1 else ''} · {batch} per call"
        for trial in range(6):
            modes = {int(r["mode"]): int(r["lifetime_cycles"]) for r in events
                     if int(r["rotation"]) == trial and int(r["batch"]) == batch}
            pair(label, trial, modes[1], modes[2], lib, path)

path = "software/results/persistent/sequences.csv"
rows = table(lib, path)
for size, label in ((65536, "64 KiB"), (262144, "256 KiB"), (1048576, "1 MiB")):
    selected = [r for r in rows if r["case"] == f"nasa-jul95-prefix-{size}" and r["requests"] == "8"]
    assert len(selected) == 16 and all(r["verified"] == "8" for r in selected)
    ipc = min(("ipc-narrow", "ipc-wide"), key=lambda route: median(
        int(r["total_cycles"]) for r in selected if r["path"] == route))
    for trial in range(4):
        modes = {r["path"]: int(r["total_cycles"]) for r in selected if int(r["trial"]) == trial}
        pair("zlib log report · " + label, trial, modes[ipc], modes["hardware"], lib, path)

path = "sel4/results/kvapp-request-size/four-key-copied/register-ipc/shared-page/matched/comparison.csv"
for r in table(sel4, path):
    if r["keys"] == "all":
        pair("B+tree multi-get", r["boot"], int(r["hybrid_ipc_cycles"]),
             int(r["protected_cycles"]), sel4, path)

path = "sel4/results/two-client-btree/register-server/throughput.csv"
for r in table(sel4, path):
    pair("B+tree GET · two clients", r["boot"], int(r["ipc_first"]) + int(r["ipc_last"]),
         int(r["protected_first"]) + int(r["protected_second"]), sel4, path)

path = "sel4/results/sel4-network-fixed-fpga-summary.json"
for p in json.loads(source(sel4, path))["payloads"]:
    for r in p["batches_with_binding"]:
        pair(f"UDP echo · {p['payload_bytes']:,} B", f"{r['trial']}/{r['ipc_slot']}",
             r["ipc_all_operations_cycles"], r["fixed_batch_with_binding_cycles"], sel4, path)

fig, ax = plt.subplots(figsize=(8.6, 6.5))
fig.subplots_adjust(left=.35, right=.86, top=.88, bottom=.13)
ax.axvline(0, color="#56616b", lw=1)
positions, labels = [], []
y = 0
network_started = False
with (here / "application-overview.csv").open("w") as f:
    writer = csv.writer(f, lineterminator="\n")
    writer.writerow(("workload", "trial", "ipc_cycles", "rpc_cycles", "cycles_saved_percent", "revision", "source"))
    for i, (label, pairs) in enumerate(groups.items()):
        if i == 0 or label == "B+tree multi-get" or (label.startswith("UDP echo") and not network_started):
            if i == 0:
                heading, color = "Library worker lifetime", "#006f77"
            elif label == "B+tree multi-get":
                heading, color = "Live service · setup excluded", "#305d95"
            else:
                heading, network_started = "33 packets · bind and unbind included", True
            y += .8 if i else 0
            ax.text(-.5, y, heading, transform=ax.get_yaxis_transform(),
                    fontsize=10, fontweight="bold", color="#263746", va="center", clip_on=False)
            y += .95
        savings = []
        for trial, ipc, rpc, rev, source_path in pairs:
            percent = 100 * (1 - rpc / ipc)
            savings.append(percent)
            writer.writerow((label, trial, ipc, rpc, f"{percent:.6f}", rev, source_path))
        m = median(savings)
        ax.errorbar(m, y, xerr=[[m - min(savings)], [max(savings) - m]],
                    fmt="o", color=color, markersize=5, capsize=3, lw=1.3)
        ax.text(1.02, y, f"{m:+.1f}%", transform=ax.get_yaxis_transform(), va="center",
                fontsize=9, color=color)
        positions.append(y)
        labels.append(label)
        y += 1
ax.set_yticks(positions, labels)
ax.set(xlim=(-10, 28), ylim=(y-.4, -0.6), xlabel="Fewer elapsed cycles with protected RPC (%)")
ax.xaxis.set_major_formatter(FuncFormatter(lambda x, _: f"{x:g}"))
ax.set_xticks([-10, -5, 0, 5, 10, 15, 20, 25])
ax.tick_params(axis="y", length=0, labelsize=9)
ax.tick_params(axis="x", labelsize=9)
ax.set_axisbelow(True)
ax.grid(axis="x", color="#d9dfe1", lw=.6)
ax.spines[["top", "right", "left"]].set_visible(False)
fig.suptitle("Protected RPC across FPGA applications", x=.035, ha="left", fontsize=15, fontweight="bold")
fig.text(.035, .921, "Cycle savings relative to ordinary seL4 IPC. Points show medians and bars span observed trials.", fontsize=9)
fig.savefig(here / "application-overview.pdf", metadata={"CreationDate": None}, bbox_inches="tight")
fig.savefig(here / "application-overview.png", dpi=180, bbox_inches="tight")
