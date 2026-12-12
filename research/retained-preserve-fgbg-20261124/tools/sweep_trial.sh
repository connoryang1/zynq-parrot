#!/bin/bash
# sweep_trial.sh <package.b64> <nbf> <session-prefix>
#
# Eviction-sensitivity sweep on one image/kernel: the 12/12 ping-pong round
# replayed (sdrain+kl+sym; each case alternates replay off/on, so it carries
# its own cold round) with no thrash and with 32, 128
# and 256 KiB data thrash per turn (+thN also runs the fixed code sled), plus
# the warm 1/1 reference. Shows how the speedup scales with how much state is
# evicted between turns. Env: ELF (required), CTRL.
set -o pipefail
PKG=$1 NBF=$2 O=$3
R=$(cd "$(dirname "$0")/.." && pwd); cd $R
: "${ELF:?set ELF}"; CTRL=${CTRL:-/home/coyang/fpga-artifacts/miss-log-20261130/control-program}
C=()
for t in "" +th32 +th128 +th256; do
  C+=(--case "48 4 8 12 12 scan scan sdrain+kl+sym$t")
done
C+=(--case '48 4 8 1 1 scan scan base')
BP_CTRL_NEW=$CTRL tools/board_session_retry.sh --package $PKG --nbf $NBF --elf $ELF --runtime-ms 6000000 --out $O "${C[@]}" 2>&1 | tail -1 & B=$!
tools/panic_watch.sh $B $O; wait $B
echo "== $O"; python3 -B tools/replayfp_summary.py $O | grep -v '^MISSLOG' | grep -E ' e2e|on=1 n=' | grep -v 'n=[0-9] whole' | cut -c1-240 | sort -u
tr -d '\r' < $O/console.log | grep -a -E 'errant|FREEZE|Oops|Kernel panic' | sort -u | head -6
true
