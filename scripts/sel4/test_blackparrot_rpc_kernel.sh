#!/bin/sh
# Exercise the real kernel adapter with mocked seL4 objects and SBI operations.
set -eu
project_root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
build_dir=$(mktemp -d)
trap 'rm -rf "$build_dir"' EXIT HUP INT TERM

for config in non-mcs mcs smp; do
    define=
    case "$config" in
        mcs) define=-DCONFIG_KERNEL_MCS ;;
        smp) define=-DENABLE_SMP_SUPPORT ;;
    esac
    ${CC:-cc} -std=gnu11 -Wall -Wextra -Werror ${CFLAGS:-} $define \
        -I"$project_root/sel4/internal" -I"$project_root/sel4/tests" \
        "$project_root/sel4/tests/protected_rpc_kernel_test.c" \
        -o "$build_dir/kernel-test-$config"
    "$build_dir/kernel-test-$config"
done

${CC:-cc} -std=gnu11 -Wall -Wextra -Werror ${CFLAGS:-} \
    -I"$project_root/sel4/internal" -I"$project_root/sel4/tests" \
    -DCONFIG_BLACKPARROT_RPC_BUDGET_UNITS=255 \
    "$project_root/sel4/tests/protected_rpc_kernel_retarget_test.c" \
    -o "$build_dir/kernel-retarget-test"
"$build_dir/kernel-retarget-test"

${CC:-cc} -std=c11 -Wall -Wextra -Werror ${CFLAGS:-} \
    -DPROTECTED_RPC_BLACKPARROT_TEST_HOOK \
    -I"$project_root/sel4/internal" -I"$project_root/sel4/include" \
    -I"$project_root/sel4/tests/mock_sel4" \
    "$project_root/sel4/src/protected_rpc.c" \
    "$project_root/sel4/src/protected_rpc_hardware_blackparrot.c" \
    "$project_root/sel4/src/protected_rpc_blackparrot_sel4.c" \
    "$project_root/sel4/tests/protected_rpc_sel4_lifecycle_test.c" \
    -o "$build_dir/sel4-lifecycle-test"
"$build_dir/sel4-lifecycle-test"

# Optional: check the exact pinned upstream return/control call sites, too.
if [ "$#" -gt 0 ]; then
    python3 "$project_root/scripts/sel4/test_rpc_kernel_patch.py" "$1"
fi
