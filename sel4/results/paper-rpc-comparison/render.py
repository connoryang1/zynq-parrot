"""Render the two panels from archived board transcripts in this repository's Git history."""
import csv
import gzip
import re
import statistics
import subprocess
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

HERE = Path(__file__).resolve().parent
LIB = "c1bc510c00e5c39fa892fc3209158552404fa1f2"
KV = "1ae384937"
records = []


def transcript(rev, path):
    data = subprocess.check_output(["git", "show", f"{rev}:{path}"], cwd=HERE)
    if path.endswith(".gz"):
        data = gzip.decompress(data)
    text = data.decode().replace("\r", "").split("RUNNER_EXIT=", 1)[0]
    if not re.search(r"CORE(?:\[0\])? PASS.*BSG PASS", text, re.S) or "Test suite failed" in text:
        raise ValueError(f"Incomplete guest: {path}")
    return text


def fields(text, marker):
    return [dict(item.split("=", 1) for item in line.split()[1:])
            for line in text.splitlines() if line.startswith(marker + " ")]


def series(ax, x, values, label, marker, color, shift):
    ax.errorbar([v + shift for v in x], [statistics.median(g) for g in values],
                yerr=[[statistics.median(g) - min(g) for g in values],
                      [max(g) - statistics.median(g) for g in values]],
                fmt=marker, color=color, markersize=6, capsize=3, label=label)


fig, (lib, kv) = plt.subplots(1, 2, figsize=(8.1, 3.4))
for batch, marker, color, shift in [(1, "o", "#17648b", -.08), (16, "s", "#a64818", .08)]:
    groups = []
    for count in (64, 128, 2048):
        ratios = []
        for trial in range(6):
            suffix = (f"public-api-r3/trial-{trial}.log.gz" if count == 64 else
                      f"worker-lifetimes/life-{count//64}-order{trial}.log.gz")
            path = "software/results/json-quote/" + suffix
            rows = [r for r in fields(transcript(LIB, path), "JSON_QUOTE") if int(r["batch"]) == batch]
            assert sorted(int(r["mode"]) for r in rows) == [0, 1, 2]
            assert all(int(r["requests"]) == count and int(r["digest"]) == 14352273844991147341 for r in rows)
            body = {r["mode"]: int(r["body"]) for r in rows}
            ratios.append(body["1"] / body["2"])
            records.append(("JSON", count, batch, trial, body["1"], body["2"], path, "generic"))
        groups.append(ratios)
    series(lib, range(3), groups, f"{batch} record" + ("s" if batch != 1 else "") + "/call",
           marker, color, shift)
lib.set(xticks=range(3), xticklabels=["64", "128", "2,048"], xlabel="Records per worker lifetime",
        ylabel="Speedup over ordinary IPC", title="a. JSON library, setup through teardown",
        ylim=(.94, 1.23))
lib.legend(loc="upper left", frameon=False, fontsize=9)
ipc_paths = (("per-key", ("software",)),
             ("whole-request", ("batched-ipc", "batched-ipc-b")),
             ("four-key limit", ("chunk4-ipc-a", "chunk4-ipc-b")))
interfaces = (("checked-words", "Checked words", "D", "#17648b", -.08),
              ("hardware", "Generic", "^", "#943d24", .08))
groups = {backend: [[], [], []] for backend, *_ in interfaces}
for trial in range(3):
    path = f"sel4/results/kvapp-request-size/kv-chunk{trial + 1}.log"
    rows = fields(transcript(KV, path), "SEL4_RPC_KVAPP")
    assert all(r["match"] == "1" and r["failures"] == "0" and
               r["checksum"] == "0xc847fc939ad9c437" for r in rows)
    cycles = {r["path"]: int(r["measured_total_cycles"]) for r in rows}
    assert len(cycles) == len(rows)
    for ix, (label, names) in enumerate(ipc_paths):
        ipc = statistics.mean(cycles[name] for name in names)
        for backend, interface, *_ in interfaces:
            rpc = cycles[backend]
            groups[backend][ix].append(ipc / rpc)
            records.append(("B+tree", 64, label, trial, ipc, rpc, path, interface))
for backend, interface, marker, color, shift in interfaces:
    series(kv, range(3), groups[backend], interface + ", 1 key", marker, color, shift)
matched = []
for trial in range(3):
    path = f"sel4/results/kvapp-request-size/four-key-copied/register-ipc/reg{trial+1}.log"
    rows = fields(transcript("e7b85ad31", path), "SEL4_RPC_KVAPP")
    order = ["chunk4-ipc-a", "ordered-copied-a", "ordered-copied-b", "chunk4-ipc-b"]
    names = [r["path"] for r in rows]
    first = names.index(order[0])
    assert names[first:first+4] == order and all(names.count(name) == 1 for name in order)
    selected = rows[first:first+4]
    assert all(r["match"] == "1" and r["failures"] == "0" and r["requests"] == "64"
               and r["lookups"] == "324" and r["checksum"] == "0xc847fc939ad9c437"
               for r in selected)
    a, b, c, d = [int(r["measured_total_cycles"]) for r in selected]
    ipc, rpc = (a+d)/2, (b+c)/2
    matched.append(ipc/rpc)
    records.append(("B+tree", 64, "four-key limit, explicit MR", trial, ipc, rpc, path, "Generic, up to 4"))
series(kv, [2], [matched], "Generic, up to 4", "o", "#176338", .2)
kv.legend(loc="upper right", frameon=False, fontsize=9)
kv.set(xticks=[0, 1, 2], xticklabels=["Per key", "Whole request", "Up to 4 keys"],
       title="b. B+tree, 64 warm multi-get requests", xlabel="Keys per ordinary IPC",
       xlim=(-.45, 2.45), ylim=(.88, 2.55))
for ax in (lib, kv):
    ax.axhline(1, lw=1, color=".4", ls="--")
    ax.spines[["top", "right"]].set_visible(False)
    ax.set_axisbelow(True)
    ax.grid(axis="y", alpha=.18)
    ax.title.set_fontsize(10)
fig.tight_layout()
fig.savefig(HERE / "rpc-comparison.pdf", metadata={"CreationDate": None})
fig.savefig(HERE / "rpc-comparison.png", dpi=200)
with (HERE / "paired-cycles.csv").open("w") as f:
    writer = csv.writer(f, lineterminator="\n")
    writer.writerow(("workload", "records_or_requests", "batch_or_ipc_path", "boot_index",
                     "ipc_cycles", "rpc_cycles", "source_path", "rpc_interface"))
    writer.writerows(records)
