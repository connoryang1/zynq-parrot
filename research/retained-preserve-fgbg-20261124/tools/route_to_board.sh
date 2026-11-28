#!/bin/bash
# Take one farm route all the way to board numbers without supervision: wait for
# the job, collect it, print timing/utilization, stage and load the overlay on the
# PYNQ-Z2, run the replay matrix with board_matrix.sh, and summarize.
# Usage: tools/route_to_board.sh <builder> <job_id> <board_prefix> [nbf_prefix] [cell ...]
#   nbf_prefix defaults to tf160 (simulation NBFs are pure program images).
# On a failed board cell it power-cycles, waits for PYNQ readiness and reloads the
# overlay (AGENTS.md recovery) but does not rerun; rerun the remaining cells by hand.
set -u
cd "$(dirname "$0")/.."
here=$PWD
ZP=/home/coyang/zynq-parrot
S=$ZP/codex-skills/bp-fpga-synthesis/scripts
HOST=${PYNQ_HOST:-xilinx@192.168.4.35}
builder=$1; job=$2; prefix=$3; nbf=${4:-tf160}; shift 3; [ $# -gt 0 ] && shift
root=$(grep '^remote_log_root=' $ZP/logs/fpga-farm/$builder/$job.env | cut -d= -f2)
until grep -qE 'PASS|FAIL|CANCEL' $root/$job/status 2>/dev/null; do sleep 120; done
st=$(cat $root/$job/status); echo "status=$st"
echo "timing_loop_warnings=$(grep -c 'Synth 8-326' $root/$job/console.log)"
# The Vivado flow forwards only whitelisted defines (three images silently lost
# the replay flags before 2026-11-28): show what synthesis actually received.
grep -a -m1 '^BP-EXPERIMENT-CONFIG' $root/$job/console.log | sed 's/^.*effective=/vivado_defines=/'
if [ "$st" != PASS ]; then
  grep -m10 '^ERROR\|CRITICAL WARNING: \[\(Place\|Route\|Timing\|DRC\)' $root/$job/console.log
  grep -q 'UTLZ-1' $root/$job/console.log && { echo "== per-module LUTs"; $here/tools/hier_util.sh $job 1500 | head -40; }
  exit 1
fi
col=$($ZP/codex-skills/bp-synthesis-farm/scripts/farm_synthesis.sh collect $builder $job $root 2>&1 | sed -n 's/^collected=//p')
[ -n "$col" ] || { echo COLLECT_FAIL; exit 1; }
echo "collected=$col"
grep -iE 'wns|tns|whs|slice|lut|bram|dsp|fmax|clock' $col/summary.txt | head -20
pkg=$(find $col -maxdepth 1 -name '*.tar.xz.b64' -print -quit)
# Board phase: hold the host-side board lock (tools/board_lock.sh) until exit.
if [[ "${BOARD_LOCK_HELD:-}" != 1 ]]; then
  exec 9>>/home/coyang/.pynq-board.lock; flock -x 9
  echo "route:$prefix pid=$$ since=$(date +%H:%M:%S)" > /home/coyang/.pynq-board.lock.holder
  trap ': > /home/coyang/.pynq-board.lock.holder' EXIT
  export BOARD_LOCK_HELD=1
fi
$S/stage_pynq_artifacts.sh "$pkg" "$HOST" > $here/$prefix.stage.log 2>&1 || { echo STAGE_FAIL; tail -5 $here/$prefix.stage.log; exit 1; }
$S/load_pynq_overlay.sh "$HOST" > $here/$prefix.load.log 2>&1 || { echo LOAD_FAIL; tail -5 $here/$prefix.load.log; exit 1; }
echo "overlay loaded"
if ! tools/board_matrix.sh $prefix $nbf "$@"; then
  echo "board cell failed: power-cycling and reloading the overlay"
  # The private power endpoint lives only in ~/power_cycle.sh; never echo it.
  PYNQ_POWER_STATE_URL=$(grep -o "http[^ \"']*" /home/coyang/power_cycle.sh | head -1) \
    $S/power_cycle_pynq.sh "$HOST" > $here/$prefix.recover.log 2>&1
  $S/wait_pynq_ready.sh "$HOST" >> $here/$prefix.recover.log 2>&1 && \
    $S/load_pynq_overlay.sh "$HOST" >> $here/$prefix.recover.log 2>&1 && echo "recovered"
  python3 tools/summarize.py $prefix
  exit 1
fi
python3 tools/summarize.py $prefix $nbf
