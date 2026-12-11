#!/usr/bin/env bash
set -eu
here=$(realpath "$(dirname "$0")")
root=$(git -C "$here" rev-parse --show-toplevel)
out=$(realpath -m "${1:?supply an output directory}")
mkdir -p "$out"
tool="${ZP_INSTALL_DIR:?}/bin/riscv64-unknown-elf"
crt="$root/logs/context-switch-drain-interlock-20261007/board-collateral/crt/dramfs_integer_crt0.o"
for name in streams ring; do
    source="$here/streams.c"
    if [[ $name == ring ]]; then
        source="$root/testing/mt_ctxtsw_nonresident_overhead_benchmark.c"
    fi
    "$tool-gcc" -O2 -ffunction-sections -fdata-sections -nostartfiles "$crt" -Wl,--gc-sections \
        --specs=dramfs.specs --specs=perch.specs -I"$root/testing" -DBP_FPGA_PROGRAM \
        -DBP_NUM_THREADS=2 -DBP_NUM_CONTEXTS=4 "$source" -o "$out/$name.elf"
    "$tool-objcopy" -O verilog "$out/$name.elf" "$out/$name.mem"
    sed -i 's/^@8/@0/' "$out/$name.mem"
    python3 "${NBF_TOOL:?}" --skip_zeros --keep_mem_zeros --config \
        --mem "$out/$name.mem" --ncpus 1 > "$out/$name.nbf"
done
