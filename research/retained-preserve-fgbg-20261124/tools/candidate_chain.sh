#!/bin/bash
# candidate_chain.sh <label> <fpga-branch> <bp-branch> <decision> <gate.done> <gate-lines> <sessions...>
# One unattended RTL candidate: launch the route (route_launch.sh), then
# image_trial.sh waits for the sim gate file (any non-PASS line cancels the
# route), waits for the route, and runs the named board sessions with $NBF and
# $ELF; finally prints learning outliers. Run the sim gate separately, writing
# <gate.done>; per AGENTS.md the gate must pass before board numbers are used.
# Example: NBF=.../k69-waittrig.nbf ELF=.../replayfp-dyn36 tools/candidate_chain.sh \
#   replay-x-r41-20261207 fpga/replay-x replay/x "r41: ..." $PWD/hw22.done 2 board-r41 board-r41b
set -u
cd "$(dirname "$0")/.."
L=$1 BR=$2 BPB=$3 D=$4 GATE=$5 GN=$6; shift 6
: "${NBF:?set NBF}" "${ELF:?set ELF}"
OUT=$(tools/route_launch.sh $L $BR "$D" $BPB) || { echo "$OUT"; exit 1; }
echo "$OUT"; LR=$(echo "$OUT" | sed -n 's/^FARM_LOG_ROOT=//p')
GATE_N=$GN SESS="$*" tools/image_trial.sh $LR $1 $GATE || exit 1
python3 -B tools/replayfp_outliers.py "$@" | grep -v "base\]"
