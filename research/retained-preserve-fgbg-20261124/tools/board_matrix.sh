#!/bin/bash
# Run replay benchmark cells on the PYNQ-Z2 board, one at a time, through the
# maintained serialized runner, and store each transcript as <prefix>-<cell>/run.log
# so tools/summarize.py reads board and simulation results alike.
# Usage: tools/board_matrix.sh <prefix> <nbf_prefix> [cell ...]
# Runs under the host-side board lock (tools/board_lock.sh) for its whole duration.
if [[ "${BOARD_LOCK_HELD:-}" != 1 ]]; then
  exec "$(dirname "$0")/board_lock.sh" run "matrix:$1" -- "$0" "$@"
fi
#   nbf_prefix: an existing simulation run prefix whose <nbf_prefix>-<cell>/prog.nbf
#   is used (NBFs are pure program images, identical across builds and delays).
# Assumes the intended overlay is already staged and loaded (load_pynq_overlay.sh).
# Stops at the first cell without [BSG-PASS]: AGENTS.md requires a power cycle and
# overlay reload before another run after a timeout or abnormal end.
set -u
cd "$(dirname "$0")/.."
HOST=${PYNQ_HOST:-xilinx@192.168.4.35}
RDIR=zynq-parrot/cosim/black-parrot-example/zynq
RUN=/home/coyang/zynq-parrot/codex-skills/bp-fpga-synthesis/scripts/run_pynq_serial.sh
prefix=$1; src=$2; shift 2
cells=("$@"); [ ${#cells[@]} -eq 0 ] && cells=(h-ref pp-ref h-t0-m2 h-t0-m4 h-t3-m2 h-t3-m4 pp-m2 pp-m4)
stage=$(mktemp -d)
for c in "${cells[@]}"; do
  n=replay-$c.nbf
  cp "$src-$c/prog.nbf" "$stage/$n"
  scp -q -o BatchMode=yes "$stage/$n" "$HOST:$RDIR/$n" || { echo "SCP_FAIL $c"; exit 1; }
done
for c in "${cells[@]}"; do
  n=replay-$c.nbf; out=$prefix-$c; mkdir -p "$out"
  # Foreground: PYNQ's SSH-session reaper killed the detached runner before
  # control-program started (2026-11-27); these runs are minutes long.
  PYNQ_CONTROL_PROGRAM_FOREGROUND=1 PYNQ_CONTROL_PROGRAM_TIMEOUT_MS=${TIMEOUT_MS:-600000} "$RUN" "$HOST" "$stage/$n" > "$out/runner.log" 2>&1
  rc=$?
  log=$(sed -n 's/^RUNNER_STARTED_PID=[0-9]* LOG=\([^ ]*\).*/\1/p' "$out/runner.log" | tail -1)
  [ -n "$log" ] && scp -q -o BatchMode=yes "$HOST:$log" "$out/run.log"
  if grep -q '\[BSG-PASS\]' "$out/run.log" 2>/dev/null; then echo "PASS $out"
  else echo "FAIL $out rc=$rc (power-cycle + reload overlay before the next run)"; rm -rf "$stage"; exit 1; fi
done
rm -rf "$stage"
echo DONE
