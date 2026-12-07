#!/bin/bash
# Sequential chain-probe sweep in one worktree (runs share the simulator's
# program/log directory). Usage:
#   testing/run_chain_sweep.sh <out-dir> <latency> "<modes>" "<sets>" "<workers>"
# Appends one summary line per run to <out-dir>/summary.txt.
set -u
out=$1 lat=$2 modes=$3 sets=$4 workers=$5
cd "$(dirname "$0")/.."
mkdir -p "$out"
for set in $sets; do
  for w in $workers; do
    for mode in $modes; do
      log="$out/m${mode}-s${set}-w${w}-lat${lat}.log"
      make -C testing run-mt_chain_probe_benchmark NUM_THREADS=2 NUM_CONTEXTS=10 \
        PREFETCH_ELS=10 CHAIN_CFLAGS="${CHAIN_CFLAGS:-}" CHAIN_MODE=$mode CHAIN_SET=$set CHAIN_WORKERS=$w \
        SIM_DEFINES="BP_AXI_MEM_PIPELINED BP_AXI_MEM_READ_LATENCY=$lat BP_AXI_MEM_READ_QUEUE_DEPTH=10" \
        > "$log" 2>&1
      rc=$?
      line=$(grep -a "Benchmark: CHAIN_PROBE" "$log" | tail -1)
      pass=$(grep -ac "chain probe streams" "$log")
      echo "lat=$lat set=$set w=$w mode=$mode rc=$rc pass=$pass $line" | tee -a "$out/summary.txt"
    done
  done
done
