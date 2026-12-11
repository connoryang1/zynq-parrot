#!/usr/bin/env bash
set -eu
root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
evidence=$(realpath "$(dirname "$0")")
out=$(realpath -m "${1:?supply an output folder}")
tool="${ZP_INSTALL_DIR:?supply BlackParrot toolchain location}/bin/riscv64-unknown-elf"
mkdir -p "$out"
patch -o "$out/monitor.c" "$root/testing/mt_protected_rpc_reference_test.c" < "$evidence/repeat.patch"
patch -o "$out/hardware.c" "$out/monitor.c" < "$evidence/hardware.patch"
crt="$root/logs/context-switch-drain-interlock-20261007/board-collateral/crt/dramfs_integer_crt0.o"
variants=(monitor hardware)
if [[ ${2:-} == --include-direct || ${2:-} == --include-leaf ]]; then
    patch -o "$out/direct.c" "$out/hardware.c" < "$evidence/direct/guest.patch"
    variants+=(direct)
fi
if [[ ${2:-} == --include-leaf ]]; then
    patch -o "$out/leaf.c" "$out/direct.c" < "$evidence/direct/leaf/guest.patch"
    patch -o "$out/leaf_monitor.c" "$out/monitor.c" < "$evidence/direct/leaf/monitor.patch"
    variants+=(leaf leaf_monitor)
fi
for variant in "${variants[@]}"; do
    "$tool-gcc" -O2 -ffunction-sections -fdata-sections -nostartfiles "$crt" -Wl,--gc-sections \
        --specs=dramfs.specs --specs=perch.specs -I"$root/sel4/internal" -DBP_FPGA_PROGRAM \
        -DBP_NUM_THREADS=2 -DBP_NUM_CONTEXTS=4 "$out/$variant.c" -o "$out/$variant.elf"
    "$tool-objcopy" -O verilog "$out/$variant.elf" "$out/$variant.mem"
    sed -i 's/^@8/@0/' "$out/$variant.mem"
    python3 "${NBF_TOOL:?supply route checkout nbf.py}" --skip_zeros --keep_mem_zeros \
        --config --mem "$out/$variant.mem" --ncpus 1 > "$out/$variant.nbf"
done
