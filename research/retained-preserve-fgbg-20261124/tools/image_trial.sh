#!/bin/bash
# image_trial.sh <farm-log-root> <session-prefix> [gate.done]
#
# Board A/B of one routed image: wait for the farm build under <farm-log-root>
# (and, if given, a sim gate's .done file: any non-PASS line cancels the build),
# print status/LUTs/WNS, then run two independent board sessions
# (<prefix>, <prefix>b; override with SESS) of the standard cells with $NBF, printing the e2e and
# phase summaries and any real freeze/oops lines.
R=$(cd "$(dirname "$0")/.." && pwd); cd $R
LR=$1 SP=$2 GATE=$3
: "${NBF:=/home/coyang/kernel29-artifacts-restored/k55-entry-fresh.nbf}" "${ELF:?set ELF}"
CTRL=${CTRL:-/home/coyang/fpga-artifacts/miss-log-20261130/control-program}
F=/home/coyang/zynq-parrot/codex-skills/bp-synthesis-farm/scripts/farm_synthesis.sh
if [ -n "$GATE" ]; then
  until [ -s "$GATE" ] && [ $(wc -l < "$GATE") -ge ${GATE_N:-1} ]; do sleep 60; done
  if grep -qv PASS "$GATE"; then echo "SIM_FAIL"; cat "$GATE"
    J=$(ls -d $LR/2026*/ | head -1); $F cancel ${BUILDER:-bp1} $(basename $J) $LR; exit 1; fi
  echo "== sim gate PASS ($GATE)"
fi
until J=$(ls -d $LR/2026*/ 2>/dev/null | head -1) && grep -qE 'PASS|FAIL|CANCEL' $J/status 2>/dev/null; do sleep 120; done
J=${J%/}; echo "== route $(cat $J/status)"; grep -E 'Slice LUTs  ' $J/summary.txt | head -1
grep -A2 'WNS(ns)' $J/summary.txt | sed -n 3p | awk '{print "WNS", $1}'
grep -q PASS $J/status || { grep -a -E 'Place 30-487|^ERROR' $J/console.log | head -3 | cut -c1-250; exit 1; }
for O in ${SESS:-$SP ${SP}b}; do
  BP_CTRL_NEW=$CTRL tools/board_session_retry.sh --package $J/black_parrot_bd_1.zynq.pynqz2.tar.xz.b64 \
    --nbf $NBF --elf $ELF --runtime-ms 4200000 --out $O \
    --case '48 4 8 12 12 scan scan sdrain+kl+sym+th256' --case '48 4 8 12 12 scan scan sdrain+kd+sym+th256' \
    --case '48 4 8 8 8 scan scan sdrain+kl+sym+th256' --case '48 4 8 4 4 scan scan sdrain+kl+sym+th256' \
    --case '48 4 8 12 12 scan scan base+th256' --case '48 4 8 1 1 scan scan base' 2>&1 | tail -1 & B=$!
  tools/panic_watch.sh $B $O; wait $B
  echo "== $O"; python3 -B tools/replayfp_summary.py $O | grep -v '^MISSLOG' | grep -E ' e2e|on=1 n=' | grep -v 'n=[0-9] whole' | cut -c1-240 | sort -u
  tr -d '\r' < $O/console.log | grep -a -E 'errant|FREEZE|Oops|Kernel panic' | sort -u | head -6
done
true
