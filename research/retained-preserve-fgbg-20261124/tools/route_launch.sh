#!/bin/bash
# route_launch.sh <label> <fpga-branch> <decision> <bp-branch>
# Admit and launch one routed PYNQ-Z2 build on farm VM $BUILDER (default bp1), after checking free
# disk and that the pushed FPGA branch's gitlink equals the BP branch tip.
# Prints FARM_JOB/FARM_LOG_ROOT; exits nonzero on any failure (a silent launch
# failure once left a board chain waiting for hours).
# Env: ZP_FPGA (FPGA worktree), BP_REPO (BP repo), PASS_ACTION, BUILDER (bp1|bp2|bp3).
L=$1 BR=$2 BPB=$4
: "${ZP_FPGA:=/home/coyang/zp-fpga-replay-20261127}" "${BP_REPO:=/home/coyang/bp-retained-preserve-20261124}"
export BP_SYNTH_DECISION="$3" BP_SYNTH_PASS_ACTION="${PASS_ACTION:-Board sessions}" BP_SYNTH_FAIL_ACTION="Inspect timing/placement; keep prior image" BP_SYNTH_CHEAPER_GATES="Verilator sim gate run in parallel; route cancelled on sim failure"
F=/home/coyang/zynq-parrot/codex-skills/bp-synthesis-farm/scripts/farm_synthesis.sh
cd /home/coyang/zynq-parrot
A=$(df --output=avail -BG / | tail -1 | tr -dc 0-9)
if [ "$A" -lt 5 ]; then  # prune farm staging copies (~900 MB each) of finished jobs
  for d in /tmp/zynq-parrot-fpga-2026*; do [ -d "$d" ] || continue; j=${d#/tmp/zynq-parrot-fpga-}
    grep -qE 'PASS|FAIL|CANCEL' /home/coyang/fpga-logs-*/$j/status 2>/dev/null && rm -rf "$d"; done
  A=$(df --output=avail -BG / | tail -1 | tr -dc 0-9); fi
[ "$A" -ge 5 ] || { echo "only ${A}G free on /; prune before routing" >&2; exit 1; }
$F admit ${BUILDER:-bp1} $L $BR $BPB 2 e_bp_unicore_zynqparrot_prefetch16k_cfg 2>&1 | tail -1
G=$(git -C $ZP_FPGA ls-tree origin/$BR import/black-parrot | awk '{print $3}')
B=$(git -C $BP_REPO rev-parse $BPB)
[ "$G" = "$B" ] || { echo "== route FAIL: gitlink $G != BP $B"; exit 1; }
OUT=$($F launch ${BUILDER:-bp1} $L $BR $BPB 2>&1)
echo "$OUT" | grep -E 'FARM_JOB|FARM_LOG_ROOT' || { echo "$OUT" | tail -5; echo "== route FAIL: launch"; exit 1; }
