#!/bin/bash
# Tenant-isolation MLP runs. The simulator model cache key does not include
# ASID/TLB defines, so this script forces a clean model the first time.
#   testing/run_tenant_sweep.sh <out-dir> <latency> "<modes>" <tenants> [asid] [dtlb4k] [itlb2m] [dtlb2m]
set -u
out=$1 lat=$2 modes=$3 tenants=$4 asid=${5:-4} dtlb=${6:-16} itlb=${7:-16} dtlb2m=${8:-2}
cd "$(dirname "$0")/.."
mkdir -p "$out"
tag="asid$asid-dtlb$dtlb-itlb$itlb-dtlb2m$dtlb2m${EXTRA_TAG:-}"
V=cosim/black-parrot-minimal-example/verilator
if [ ! -f "$V/obj_dir/.tenant-$tag" ]; then
  rm -f "$V"/obj_dir/.build_config-* "$V"/obj_dir/.tenant-*
fi
for mode in $modes; do
  log="$out/m${mode}-t${tenants}-lat${lat}-$tag.log"
  timeout 2700 make -C testing run-mt_tenant_probe_benchmark NUM_THREADS=2 NUM_CONTEXTS=10 \
    PREFETCH_ELS=10 TENANT_MODE=$mode TENANT_COUNT=$tenants \
    SIM_DEFINES="BP_AXI_MEM_PIPELINED BP_AXI_MEM_READ_LATENCY=$lat BP_AXI_MEM_READ_QUEUE_DEPTH=10 BP_ASID_WIDTH=$asid BP_DTLB_ELS_4K=$dtlb BP_ITLB_ELS_2M=$itlb BP_DTLB_ELS_2M=$dtlb2m ${EXTRA_DEFINES:-}" \
    > "$log" 2>&1
  rc=$?
  touch "$V/obj_dir/.tenant-$tag"
  line=$(grep -a "Benchmark: TENANT_PROBE" "$log" | tail -1)
  pass=$(grep -ac "isolated tenant probes" "$log")
  echo "lat=$lat tenants=$tenants mode=$mode $tag rc=$rc pass=$pass $line" | tee -a "$out/summary.txt"
done
