#!/bin/bash
# Wait until the replay session's kways K=4 route reports PASS/FAIL/CANCEL
# (bp1 free), then route this session's candidates on bp1 one at a time.
# Each line printed is a milestone for a monitor.
set -u
F=/home/coyang/zynq-parrot/codex-skills/bp-synthesis-farm/scripts/farm_synthesis.sh
cd /home/coyang/zynq-parrot
if [ "${SKIP_WAIT:-0}" != 1 ]; then
until ls /home/coyang/fpga-logs-replay-kways4-r42b-*/2026*/status >/dev/null 2>&1 \
      && grep -qE 'PASS|FAIL|CANCEL' /home/coyang/fpga-logs-replay-kways4-r42b-*/2026*/status; do
  sleep 120
done
fi
echo "BP1_FREE $(date +%H:%M) kways4=$(cat /home/coyang/fpga-logs-replay-kways4-r42b-*/2026*/status | tail -1)"
route() {  # label top-branch bp-branch cfg decision
  local label=$1 top=$2 bp=$3 cfg=$4
  export BP_SYNTH_DECISION="$5"
  export BP_SYNTH_CHEAPER_GATES="Directed full-core Verilator gates pass; routing gives fit/timing and the board image"
  export BP_SYNTH_PASS_ACTION="Board sessions under board_lock.sh"
  export BP_SYNTH_FAIL_ACTION="Inspect timing/placement; keep the prior image"
  $F admit bp1 "$label" "$top" "$bp" 2 "$cfg" 2>&1 | tail -1
  local out; out=$($F launch bp1 "$label" "$top" "$bp" 2>&1)
  local root job
  root=$(echo "$out" | sed -n 's/^FARM_LOG_ROOT=//p'); job=$(echo "$out" | sed -n 's/^FARM_JOB=//p')
  [ -n "$root" ] && [ -n "$job" ] || { echo "ROUTE_LAUNCH_FAIL $label"; echo "$out" | tail -5; return 1; }
  echo "ROUTE_STARTED $label job=$job root=$root"
  until grep -qE 'PASS|FAIL|CANCEL' "$root/$job/status" 2>/dev/null; do sleep 120; done
  echo "ROUTE_DONE $label status=$(cat $root/$job/status) root=$root job=$job"
}
route sel4-rpc-retarget-r1 fpga/sel4-rpc-retarget experiment/sel4-rpc-retarget \
  e_bp_unicore_zynqparrot_sel4_cfg \
  "Does the RETARGET command keep the seL4 RPC endpoint's fit/timing and pass the board park/multi-client tests?"
route nano-delay160-r1 fpga/nano-delay160 experiment/nano-exact-6c79a4210 \
  e_bp_unicore_zynqparrot_prefetch5_cfg \
  "Run Nano and divergent interleaving on the board in the +160-cycle HP0 latency regime"
echo "ROUTES_ALL_DONE $(date +%H:%M)"
