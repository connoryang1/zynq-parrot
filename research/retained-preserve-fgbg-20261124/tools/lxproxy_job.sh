#!/bin/bash
# Linux-proxy ping-pong in sim: lxproxy_job.sh <prefix> <lanes> <wide 0|1>
# ~448 replayed lines per switch (4 KiB switch code + 4 KiB hot code = the 128-entry code half; 8 KiB
# kernel-like data + 12 KiB hot data), a 4 KiB/2 KiB exit path (futex_wait /
# schedule stand-in) and a +th256-like stream (64 KiB code, 256 KiB data).
# Cells: pp-ref (off + warm) and pp-m2 (wake trigger). Summary via summarize.py.
cd /home/coyang/zynq-parrot-retained-preserve-20261124/research/retained-preserve-fgbg-20261124
P=$1 L=$2 W=$3
B="BP_PREFETCH_SINGLE_ID BP_REPLAY_FAST_SCAN BP_REPLAY_PROTECT BP_REPLAY_CHAIN BP_REPLAY_ICACHE_NODRAIN BP_L2_FILTER_BACKPRESSURE BP_L2_FILTER_STATUS BP_NO_FPU BP_ZP_LEAN BP_FREEZE_OBSERVE BP_REPLAY_IMERGE BP_IPREFIX_ENTRIES=512"
[ "$W" = 1 ] && B="$B BP_REPLAY_WIDE_FILL"
export TOPV=/home/coyang/zp-fpga-replay-20261127/cosim/black-parrot-example/v BUFFER=0 I_LINES=0 D_LINES=0 PF_FULL=1 RINST=1 DRE=512 BUILD_JOBS=4 DBG_DEFINES="$B"
export PF_ELS=$L PF_OUT=$L IPF_ELS=12 L2_BANKS=1
rm -f $P.done   # the model does not depend on the program; reuse it
M=${MODEL:-/home/coyang/sim-models/$P}   # MODEL=<dir> reuses another job's model
XCFLAGS="${XC:--DIPX_ENTRIES=512 -DDSLOT_MAX=512 -DSW_CODE_KIB=4 -DSW_KIB=8 -DHOT_CODE_KIB=4 -DHOT_KIB=12 -DEXIT_CODE_KIB=4 -DEXIT_KIB=2 -DSTREAM_CODE_KIB=64 -DSTREAM_KIB=256 -DTAIL_KIB=16}" \
  timeout 14000 tools/matrix.sh $P $M ${CELLS:-pp-ref pp-m2} > $P.matrix.log 2>&1
python3 tools/summarize.py $P 2>&1 | tail -4
echo "lxproxy $P lanes=$L wide=$W: $(tr '\n' ' ' < $P.done) | $(python3 tools/summarize.py $P 2>&1 | grep pp-m2 | sed 's/  */ /g')"
