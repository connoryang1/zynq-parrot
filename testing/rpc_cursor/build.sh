#!/usr/bin/env bash
set -euo pipefail
: "${ZP_INSTALL_DIR:?set ZP_INSTALL_DIR to the BlackParrot cross-toolchain directory}"
root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
out=$(realpath -m "${1:?supply an output directory}")
mkdir -p "$out"
cd "$root"
crt=logs/context-switch-drain-interlock-20261007/board-collateral/crt/dramfs_integer_crt0.o
"$ZP_INSTALL_DIR/bin/riscv64-unknown-elf-gcc" -O2 -ffixed-s1 -ffunction-sections -fdata-sections \
    -nostartfiles "$crt" -Wl,--gc-sections --specs=dramfs.specs --specs=perch.specs -DBP_FPGA_PROGRAM \
    -DBP_RPC_CURSOR_BENCH -DBP_THREAD_RESUME_SAMPLES=137 -DBP_NUM_THREADS=2 -DBP_NUM_CONTEXTS=4 \
    -Isoftware/include -Isel4/include -Isel4/internal -Isel4/tests/mock_sel4 \
    testing/mt_protected_rpc_thread_resume_benchmark.c sel4/src/protected_rpc.c \
    sel4/src/protected_rpc_hardware_blackparrot.c sel4/src/protected_rpc_blackparrot_server.c \
    sel4/src/protected_rpc_sel4.c -o "$out/cursor.elf"
"$ZP_INSTALL_DIR/bin/riscv64-unknown-elf-objcopy" -O verilog "$out/cursor.elf" "$out/cursor.mem"
sed -i 's/^@8/@0/' "$out/cursor.mem"
python3 "${NBF_TOOL:?set NBF_TOOL to the route checkout nbf.py}" --skip_zeros --keep_mem_zeros \
    --config --mem "$out/cursor.mem" --ncpus 1 > "$out/cursor.nbf"
sha256sum "$crt" "$out/cursor.elf" "$out/cursor.nbf"
