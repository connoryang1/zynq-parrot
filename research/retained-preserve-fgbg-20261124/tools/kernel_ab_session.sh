#!/bin/bash
# Two-stage board A/B for a kernel change on the Linux replay image.
# Stage 1 runs the cells with the NBF given (remapped code table); stage 2
# re-measures the kernel code table from stage 1's replay-off windows
# (gen_measured_prefix.py, 380 lines, min 0.2), rebuilds the NBF and reruns,
# so a stale remapped table cannot confound the comparison.
# Usage: kernel_ab_session.sh <out-prefix> <nbf> <System.map> <linux-tree> <elf> <package.b64> <case>...
set -u
cd "$(dirname "$0")/.."
OUT=$1 NBF=$2 MAP=$3 K=$4 ELF=$5 PKG=$6; shift 6
CASES=(); for c in "$@"; do CASES+=(--case "$c"); done
run() {
  BP_CTRL_NEW=${BP_CTRL_NEW:-/home/coyang/fpga-artifacts/miss-log-20261130/control-program} tools/board_session_retry.sh \
    --package "$PKG" --nbf "$1" --elf "$ELF" --runtime-ms 4200000 --out "$2" "${CASES[@]}" 2>&1 | tail -1
  python3 -B tools/replayfp_summary.py "$2" | grep -v '^MISSLOG' | grep -E ' e2e ' | cut -c1-330
  python3 -B tools/replayfp_summary.py "$2" | grep 'on=1' | grep -oE '^.{30}|lat [0-9/]+' | paste - -
  tr -d '\r' < "$2/console.log" | grep -a -iE 'errant|FREEZE|Oops|panic' | head -3
}
run "$NBF" "$OUT"
python3 -B tools/gen_measured_prefix.py "$OUT" "$MAP" "prefix-$OUT-fresh.h" 380 0.2 | tail -1
tools/make_prefix_nbf.sh "$K" "prefix-$OUT-fresh.h" "${NBF%.nbf}-fresh.nbf" 2>&1 | tail -1
run "${NBF%.nbf}-fresh.nbf" "$OUT-f"
