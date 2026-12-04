#!/bin/bash
# Sim job queue: keeps up to SIMQ_N (default 3) sim jobs running from simq/queue.
# A job is any bash script dropped into simq/queue/<NN-name>.sh (run in name
# order). Its output goes to simq/done/<name>.log; the last line it prints
# should be a one-line summary. The runner exits once the queue is empty and
# nothing is running, so a background launch notifies on completion.
# Helpers for jobs: tools/bpwt.sh makes an isolated BP worktree for RTL variants
# (pass it to run_native_src.sh/matrix.sh as BP_SRC).
cd "$(dirname "$0")/.."
Q=simq; N=${SIMQ_N:-3}
declare -A pids
while :; do
  for j in "${!pids[@]}"; do
    if ! kill -0 "${pids[$j]}" 2>/dev/null; then
      wait "${pids[$j]}"; rc=$?
      mv "$Q/running/$j" "$Q/done/$j"
      echo "$(date +%H:%M) done rc=$rc $j: $(tail -1 "$Q/done/${j%.sh}.log" | cut -c1-200)"
      unset "pids[$j]"
    fi
  done
  while [ ${#pids[@]} -lt "$N" ]; do
    next=$(ls "$Q/queue" 2>/dev/null | sort | head -1)
    [ -n "$next" ] || break
    mv "$Q/queue/$next" "$Q/running/$next"
    bash "$Q/running/$next" > "$Q/done/${next%.sh}.log" 2>&1 &
    pids[$next]=$!
    echo "$(date +%H:%M) start $next"
  done
  [ ${#pids[@]} -eq 0 ] && [ -z "$(ls "$Q/queue")" ] && exit 0
  sleep 30
done
