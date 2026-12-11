#!/usr/bin/env bash
# Recompute four paper results from pinned public sources in a temporary directory.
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

checkout "$work/sel4" 5684c0789db4aa530d65bfc3619356ff1e056083 <<'PATHS'
/sel4/results/matched-monitor/*.log
/sel4/results/matched-monitor/cycles.csv
/sel4/results/matched-monitor/summarize.py
/sel4/results/kvapp-request-size/summarize.py
/sel4/results/kvapp-request-size/four-key-copied/register-ipc/shared-page/compare.py
/sel4/results/kvapp-request-size/four-key-copied/register-ipc/shared-page/matched/page?.log
/sel4/results/kvapp-request-size/four-key-copied/register-ipc/shared-page/matched/comparison.csv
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
