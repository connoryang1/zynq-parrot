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

checkout "$work/sel4" 716701a4321815a7bfe5983811bf92baa690ee52 <<'PATHS'
/sel4/results/asidtag-r3-area/*-vivado.txt
/sel4/results/asidtag-r3-area/compare.py
/sel4/results/asidtag-r3-area/comparison.txt
/sel4/results/asidtag-r3-area/clock/frq?.log
/sel4/results/asidtag-r3-area/clock/compare.py
/sel4/results/asidtag-r3-area/clock/paired.csv
/sel4/results/matched-monitor/*.log
/sel4/results/matched-monitor/cycles.csv
/sel4/results/matched-monitor/summarize.py
/sel4/results/matched-monitor/direct/leaf/summarize.py
/sel4/results/matched-monitor/parser/json*.log
/sel4/results/matched-monitor/parser/cycles.csv
/sel4/results/matched-monitor/parser/catalog/catalog*.log
/sel4/results/matched-monitor/parser/catalog/cycles.csv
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
/sel4/results/two-service-btree/register-batches/reuse-model/trace/pinned/previous-window/
PATHS
checkout "$work/library" 77ad7562d88d2f74e44c6ebae8405c3ef3359b63 <<'PATHS'
/software/applications/json_quote/check_target.py
/software/applications/json_quote/summarize_fpga.py
/software/results/json-quote/public-api-r3/trial-?.log.gz
/software/results/json-quote/public-api-r3/summary.txt
/software/results/event-report/distinct-days/framing/
/software/results/alignment/fpga/*-raw.log
/software/results/alignment/runtime-premium/paired.csv
/software/results/alignment/runtime-premium/hash-calls.csv
/testing/library_hash_granularity.py
/testing/library_runtime_premium.py
/software/results/alignment/runtime-premium/lz4-layout/
/software/results/library-fixtures.json
/testing/library_payload_costs/summarize_fpga.py
/testing/check_library_target.py
PATHS

root=$(cd "$(dirname "$0")/.." && pwd)
correction="$root/sel4/results/asidtag-r3-area/frontend-correction"
python3 "$correction/summarize-replay.py" "$root/sel4/results/matched-monitor/parser/catalog/cycles.csv" \
    "$root/sel4/results/paper-rpc-comparison/independent-clients/paced/latency.csv" | cmp - "$correction/original-summary.csv"
replay="$correction/replay"
python3 "$correction/check-routed-timing.py" "$correction/vivado.txt"
python3 "$root/sel4/results/matched-monitor/direct/leaf/summarize.py" --directory "$replay" --prefix catalog | cmp - "$replay/catalog-cycles.csv"
python3 "$root/sel4/results/paper-rpc-comparison/independent-clients/paced/compare.py" --directory "$replay" | cmp - "$replay/latency.csv"
python3 "$correction/summarize-replay.py" "$replay/catalog-cycles.csv" "$replay/latency.csv" | cmp - "$replay/summary.csv"
echo 'Verified the corrected processor on twelve FPGA boots with the original applications.'
linux_catalog="$root/sel4/results/matched-monitor/parser/catalog/linux"
python3 "$linux_catalog/summarize.py" "$linux_catalog"/boot{1,2,3}.log.gz | cmp - "$linux_catalog/fpga.csv"
echo 'Verified Linux direct calls, Unix sockets and shared-memory futex IPC on three FPGA boots.'
peer="$root/sel4/results/context-residency/unrelated"
python3 "$peer/summarize.py" --scheduled "$peer"/sched?.log.gz | cmp - "$peer/scheduled.csv"
python3 "$peer/summarize.py" --peer-progress "$peer"/sched?.log.gz | cmp - "$peer/peer-progress.csv"
python3 "$peer/summarize.py" --peer-milestones "$peer"/sched?.log.gz | cmp - "$peer/peer-milestones.csv"
frames="$root/sel4/results/kvapp-register-liveness/kernel-fastpath/timing"
python3 "$frames/summarize.py" "$frames"/timereg?.log | cmp - "$frames/frame-cycles.csv"
cursor="$root/sel4/results/stateful-cursor-fpga/equal-resume"
python3 "$root/testing/rpc_cursor/storage.py" "$cursor"/store?.log | cmp - "$cursor/summary.csv"
echo 'Verified the instrumented IPC frame windows and matched two-field cursor control (3 boots each).'
queue_model="$root/sel4/results/two-service-btree/register-batches/reuse-model"
udp_cross="$root/sel4/results/network-packet-costs/bursts/reuse/crossover"
python3 "$queue_model/check.py" "$queue_model"/reuse?.log | cmp - "$queue_model/measured.csv"
python3 "$udp_cross/../summarize.py" --crossover "$udp_cross"/cross?.log.gz | cmp - "$udp_cross/cycles.csv"
python3 "$queue_model/decision-cost.py" | cmp - "$queue_model/decision-cost.csv"
ready="$queue_model/mixed/online/lookahead"
trace="$queue_model/trace"
python3 "$ready/compare.py" "$ready"/boot?.log.gz | cmp - "$ready/cycles.csv"
python3 "$trace/compare.py" --lookahead "$trace"/lookahead/boot?.log.gz | cmp - "$trace/lookahead/cycles.csv"
batched="$trace/lookahead/batching"
python3 "$batched/compare.py" "$batched"/boot?.log.gz | cmp - "$batched/cycles.csv"
echo 'Verified 32 stratified queue windows at two batch sizes and three placements (3 boots).'
echo 'Verified queued-destination decisions on constructed and cache-replay schedules (6 boots).'
counts="$root/sel4/results/kvapp-register-liveness/kernel-fastpath/counters"
python3 "$counts/summarize.py" "$counts"/count?.log | cmp - "$counts/counts.csv"
echo 'Verified Call and ReplyRecv fastpath counters for each index phase (2 boots).'
control="$work/library/software/results/json-quote/public-api-r3"
for trial in {0..5}; do
    gzip -dc "$control/trial-$trial.log.gz" > "$work/control-$trial.log"
done
python3 "$work/library/software/applications/json_quote/summarize_fpga.py" --r3-controls "$work"/control-?.log | cmp - "$control/summary.txt"
echo 'Verified recorded binding denial, fault, budget expiry and recovery controls (6 boots).'

sessions="$root/sel4/results/paper-rpc-comparison/independent-clients"
python3 "$sessions/compare.py" "$sessions"/rotation?.log.gz | cmp - "$sessions/cycles.csv"
python3 "$sessions/paced/compare.py" | cmp - "$sessions/paced/latency.csv"
python3 "$sessions/paced/compare.py" --backlog | cmp - "$sessions/paced/backlog.csv"
python3 "$sessions/paced/compare.py" --sessions | cmp - "$sessions/paced/sessions.csv"
echo 'Verified paced JSON release-to-reply times and complete request coverage (6 boots).'
echo 'Verified dependent JSON sessions using scalar and cross-session calls (6 boots).'
buffers="$root/sel4/results/paper-rpc-comparison/log-report-buffers"
paced="$root/sel4/results/network-packet-costs/bursts/arrivals/fpga"
python3 "$paced/compare.py" --paired-packets | cmp - "$paced/paired-packets.csv"
wire="$root/sel4/results/network-packet-costs/wire-control"
python3 "$buffers/summarize.py" "$buffers"/boot?.log.gz | cmp - "$buffers/fpga.csv"
sh "$wire/lwip/build.sh" "$root" "$work/host-lwip.so"
for boot in 1 2; do
    python3 "$wire/guest/verify.py" "$work/host-lwip.so" "$wire/guest/live-$boot.tsv" --guest "$wire/guest/guest-$boot.txt"
done

monitor="$work/sel4/sel4/results/matched-monitor"
index="$work/sel4/sel4/results/kvapp-request-size/four-key-copied/register-ipc/shared-page/matched"
premium="$work/library/software/results/alignment/runtime-premium"
decoder="$premium/lz4-layout"
python3 "$work/library/testing/library_runtime_premium.py" | cmp - "$premium/paired.csv"
python3 "$work/library/testing/library_hash_granularity.py" | cmp - "$premium/hash-calls.csv"
echo 'Verified four-library handler, runtime and protected-call comparisons (12 boots).'
parser="$work/library/software/results/event-report/distinct-days/framing"

area="$work/sel4/sel4/results/asidtag-r3-area"
python3 "$area/compare.py" | cmp - "$area/comparison.txt"
python3 "$area/clock/compare.py" | cmp - "$area/clock/paired.csv"
echo 'Verified resource counts, timing closure and clock calibration (2 builds, 6 boots).'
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

previous="$reuse/trace/pinned/previous-window"
python3 "$previous/../compare.py" --header "$previous/trace_requests.h" "$previous"/previous?.log | cmp - "$previous/cycles.csv"
python3 "$previous/score.py" > "$work/previous.csv"
cmp "$work/previous.csv" "$previous/predicted.csv"
for prefix in json catalog; do
    records="$monitor/parser"
    if [[ $prefix == catalog ]]; then records="$records/catalog"; fi
    python3 "$monitor/direct/leaf/summarize.py" --directory "$records" --prefix "$prefix" > "$work/$prefix.csv"
    cmp "$work/$prefix.csv" "$records/cycles.csv"
done

python3 - "$work" <<'PY'
import csv
from pathlib import Path
from statistics import mean, median
import sys

folder = Path(sys.argv[1])
for workload in ("json", "catalog"):
    with (folder / f"{workload}.csv").open() as source:
        rows = list(csv.DictReader(source))
    saved, percentages = [], []
    for replica in ("1", "2", "3"):
        trial = [r for r in rows if r["replica"] == replica]
        hw = mean(float(r["cycles_per_call"]) for r in trial if r["path"] == "hardware")
        sw = mean(float(r["cycles_per_call"]) for r in trial if r["path"] == "monitor")
        saved.append(sw - hw)
        percentages.append(100 * (1 - hw / sw))
    print(f"Bare-metal {workload}: {median(saved):.0f} fewer cycles per parse ({median(percentages):.1f}%).")
with (folder / "previous.csv").open() as source:
    previous = median(float(r["extra_percent"]) for r in csv.DictReader(source))
print(f"Cache replay: {previous:.1f}% more cycles when acting on previous-window traffic.")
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
