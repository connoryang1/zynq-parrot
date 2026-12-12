#!/bin/bash
# Per-module LUT breakdown of a farm route (also a failed one) from its opt
# checkpoint on the builder. Prints instances above a LUT threshold.
# Usage: tools/hier_util.sh <job_id> [min_luts=1000] [depth=12]   (builder bp1)
job=$1; min=${2:-1000}; depth=${3:-12}
out=/tmp/claude-1001/-home-coyang-zynq-parrot/33946847-b1d6-44b3-b4d9-c4808a0d475e/scratchpad/hier_$job.rpt
ssh -o BatchMode=yes -p 30041 coyang@haight.chillysky.com "D=/tmp/zynq-parrot-fpga-$job/cosim/black-parrot-example/vivado/black_parrot_bd_proj.runs/impl_1; \
  ls \$D/black_parrot_bd_1_wrapper_opt.dcp >/dev/null || exit 2; \
  printf 'open_checkpoint %s\nreport_utilization -hierarchical -hierarchical_depth %s -file /tmp/hier_%s.rpt\n' \$D/black_parrot_bd_1_wrapper_opt.dcp $depth $job > /tmp/hier_$job.tcl; \
  /tools/Xilinx/Vivado/2024.2/bin/vivado -mode batch -nojournal -nolog -source /tmp/hier_$job.tcl > /tmp/hier_$job.log 2>&1" || { echo HIER_FAIL; exit 1; }
scp -q -P 30041 coyang@haight.chillysky.com:/tmp/hier_$job.rpt "$out" || exit 1
awk -F'|' -v m=$min 'NF>4 {n=$4; sub(/\(.*/,"",n); gsub(/ /,"",n); i=$2; sub(/ +$/,"",i); if (n+0>m) printf "%7d %s\n", n, i}' "$out"
