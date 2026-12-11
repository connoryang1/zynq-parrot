#!/usr/bin/env bash
# Recompute paper results from pinned public sources in a temporary directory.
set -euo pipefail
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
repo=https://github.com/connoryang1/zynq-parrot.git
export PYTHONOPTIMIZE=0

checkout() {
    local dest=$1 revision=$2
    git init -q "$dest"
    git -C "$dest" remote add origin "$repo"
    git -C "$dest" config remote.origin.promisor true
    git -C "$dest" config remote.origin.partialclonefilter blob:none
    git -C "$dest" config core.sparseCheckout true
    cat > "$dest/.git/info/sparse-checkout"
    git -C "$dest" fetch -q --depth=1 --filter=blob:none origin "$revision"
    git -C "$dest" checkout -q --detach "$revision"
}

checkout "$work/sel4" 7323dfc9949381bc46996fb04cb597401b461126 <<'PATHS'
/sel4/results/matched-monitor/*.log
/sel4/results/matched-monitor/cycles.csv
/sel4/results/matched-monitor/summarize.py
/sel4/results/kvapp-request-size/summarize.py
/sel4/results/kvapp-request-size/four-key-copied/register-ipc/shared-page/compare.py
/sel4/results/kvapp-request-size/four-key-copied/register-ipc/shared-page/matched/page?.log
/sel4/results/kvapp-request-size/four-key-copied/register-ipc/shared-page/matched/comparison.csv
/sel4/results/network-packet-costs/bursts/burst?.log
/sel4/results/network-packet-costs/bursts/cycles.csv
/sel4/results/network-packet-costs/bursts/summarize.py
/sel4/results/network-packet-costs/bursts/arrivals/*.py
/sel4/results/network-packet-costs/bursts/arrivals/fpga/pace?.log.gz
/sel4/results/network-packet-costs/bursts/arrivals/fpga/compare.py
/sel4/results/network-packet-costs/bursts/arrivals/fpga/schedule.h
/sel4/results/network-packet-costs/bursts/arrivals/fpga/results.csv
/sel4/results/two-service-btree/register-batches/reuse-model/mixed/online/onl?.log
/sel4/results/two-service-btree/register-batches/reuse-model/mixed/online/cycles.csv
/sel4/results/two-service-btree/register-batches/reuse-model/mixed/online/compare.py
/sel4/results/two-service-btree/register-batches/reuse-model/trace/trace_requests.h
/sel4/results/two-service-btree/register-batches/reuse-model/trace/pinned/pin?.log
/sel4/results/two-service-btree/register-batches/reuse-model/trace/pinned/cycles.csv
/sel4/results/two-service-btree/register-batches/reuse-model/trace/pinned/compare.py
PATHS
checkout "$work/library" 77ad7562d88d2f74e44c6ebae8405c3ef3359b63 <<'PATHS'
/software/results/event-report/distinct-days/framing/
/software/results/alignment/runtime-premium/lz4-layout/
/software/results/library-fixtures.json
/testing/library_payload_costs/summarize_fpga.py
/testing/check_library_target.py
PATHS

monitor="$work/sel4/sel4/results/matched-monitor"
index="$work/sel4/sel4/results/kvapp-request-size/four-key-copied/register-ipc/shared-page/matched"
decoder="$work/library/software/results/alignment/runtime-premium/lz4-layout"
parser="$work/library/software/results/event-report/distinct-days/framing"

python3 "$monitor/summarize.py" "$monitor"/mon?.log "$monitor"/banked?.log | cmp - "$monitor/cycles.csv"
echo 'Verified software monitor and hardware call timings (6 boots).'
python3 "$work/library/testing/library_payload_costs/summarize_fpga.py" "$decoder"/layout?.log.gz | cmp - "$decoder/cycles.csv"
echo 'Verified bare-metal LZ4 buffer layout results (3 boots).'
python3 "$parser/compare.py" > "$work/parser.csv" 2> "$work/parser-summary.txt" || { cat "$work/parser-summary.txt" >&2; exit 1; }
cmp "$work/parser.csv" "$parser/fpga.csv"
cmp "$work/parser-summary.txt" "$parser/summary.txt"
echo 'Verified seL4 JSON worker processing and lifetime results (6 boots).'
python3 "$index/../compare.py" --matched-page "$index"/page?.log | cmp - "$index/comparison.csv"
echo 'Verified seL4 index results against matched register/shared-page IPC (3 boots).'

network="$work/sel4/sel4/results/network-packet-costs/bursts/arrivals/fpga"
reuse="$work/sel4/sel4/results/two-service-btree/register-batches/reuse-model"
python3 "$network/compare.py" > "$work/network.csv"
cmp "$work/network.csv" "$network/results.csv"
python3 "$reuse/mixed/online/compare.py" "$reuse"/mixed/online/onl?.log > "$work/queue.csv"
cmp "$work/queue.csv" "$reuse/mixed/online/cycles.csv"
python3 "$reuse/trace/pinned/compare.py" "$reuse"/trace/pinned/pin?.log > "$work/pinned.csv"
cmp "$work/pinned.csv" "$reuse/trace/pinned/cycles.csv"

python3 - "$work" <<'PY'
import csv
from pathlib import Path
from statistics import median
import sys

folder = Path(sys.argv[1])
with (folder / "network.csv").open() as source:
    p99 = {(int(r["day"]), int(r["boot"]), r["mode"]): float(r["fpga_p99_ms"])
           for r in csv.DictReader(source)}
for day in (1, 2, 3):
    saving = median(100 * (1 - p99[day, boot, "fixed"] / p99[day, boot, "ipc"])
                    for boot in (1, 2, 3))
    print(f"Network schedule {day}: {saving:.1f}% lower p99 response time.")
with (folder / "queue.csv").open() as source:
    rows = list(csv.DictReader(source))
for shape in ("0", "1"):
    saving = median(100 * (1 - int(r["known_length"]) / int(r["ipc"]))
                    for r in rows if r["shape"] == shape)
    print(f"Queue schedule {int(shape) + 1}: {saving:.1f}% fewer cycles with selective binding.")
with (folder / "pinned.csv").open() as source:
    rows = list(csv.DictReader(source))
deltas = []
for boot, order in sorted({(r["boot"], r["pass"]) for r in rows}):
    windows = [r for r in rows if (r["boot"], r["pass"]) == (boot, order)]
    counts = [sum(int(r[f"calls_worker{w}"]) for r in windows) for w in (0, 1)]
    busy = counts.index(max(counts))
    pinned = sum(int(r[f"pin{busy}_cycles"]) for r in windows)
    ipc = sum(int(r["ordinary_cycles"]) for r in windows)
    deltas.append(100 * (pinned / ipc - 1))
print(f"Cache replay: {median(deltas):.1f}% more cycles with the busier worker bound.")
PY
