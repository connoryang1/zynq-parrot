#!/usr/bin/env bash
# Run the archived batch callback and service against the C transport hook.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(git -C "$here" rev-parse --show-toplevel)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
mkdir -p "$scratch/sel4/sel4test" "$scratch/include/sel4"
touch "$scratch/include/sel4/config.h"
for file in sel4_rpc_server.c sel4_rpc_adapter_test.c; do
    git -C "$root" show "53d7a40e3:sel4/sel4test/$file" > "$scratch/sel4/sel4test/$file"
done
(cd "$scratch" && git apply "$here/guest.patch")
# Include the two complete application functions exactly as built in the guest.
sed -n '/^static protected_rpc_status_t batch_word_handler(/,/^}/p' \
    "$scratch/sel4/sel4test/sel4_rpc_server.c" > "$scratch/handlers.h"
sed -n '/^static int kvapp_checked_batch(/,/^}/p' \
    "$scratch/sel4/sel4test/sel4_rpc_adapter_test.c" >> "$scratch/handlers.h"
cd "$root"
runner=()
case "${1:-native}" in
    native)
        compiler=gcc
        flags=(-O2 -flto -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie)
        ;;
    rv64)
        compiler=${RV64_CC:-riscv64-unknown-elf-gcc}
        flags=(-O3 -march=rv64imafdc_zicsr_zifencei -mabi=lp64d -ffunction-sections -fdata-sections -Wl,--gc-sections)
        runner=("${QEMU_RISCV64:-qemu-riscv64}")
        ;;
    *) echo "usage: $0 [native|rv64]" >&2; exit 2 ;;
esac
"$compiler" -std=c11 -Werror=implicit-function-declaration "${flags[@]}" \
    -DPROTECTED_RPC_BLACKPARROT_TEST_HOOK -DPROTECTED_RPC_BLACKPARROT_SERVER_TEST_HOOK \
    -I"$scratch" -I"$scratch/include" -Isel4/tests/mock_sel4 -Isel4/include -Isel4/internal \
    -Isel4/sel4test sel4/sel4test/sel4_rpc_search_service.c \
    sel4/src/protected_rpc_hardware_blackparrot.c sel4/src/protected_rpc_blackparrot_server.c \
    "$here/check_host.c" -o "$scratch/check"
"${runner[@]}" "$scratch/check"
