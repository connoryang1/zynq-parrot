#!/bin/sh
# Configure the pinned sel4test RPC case for the BlackParrot RV64 platform.

set -eu

if [ "$#" -ne 2 ]; then
    echo "usage: $0 /path/to/sel4test-checkout /path/to/build-dir" >&2
    exit 2
fi

checkout=$(realpath "$1")
build_dir=$2
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
project_root=$(realpath "$script_dir/../..")
rpc_network=${SEL4_RPC_NETWORK:-OFF}
printer_regex='^SEL4IPCRPC0002$'
if [ "$rpc_network" = ON ]; then
    printer_regex='^SEL4NETWORK0001$'
fi
if [ "${SEL4_NETWORK_DIRECT_REFERENCE:-OFF}" = ON ]; then
    printer_regex='^SEL4NETWORKDIRECT0001$'
fi
# Baseline-validation and workload studies select their own test.
printer_regex=${SEL4_PRINTER_REGEX:-$printer_regex}
network_patch="$project_root/sel4/patches/sel4test-rpc-network.patch"
# Remove only this optional overlay before validating/reapplying its base.
if git -C "$checkout/projects/sel4test" apply --reverse --check "$network_patch" 2>/dev/null; then
    git -C "$checkout/projects/sel4test" apply --reverse "$network_patch"
fi
rpc_smoke=${SEL4_RPC_SMOKE:-OFF}
rpc_fault_injection=${SEL4_RPC_FAULT_INJECTION:-OFF}
validation_patch="$project_root/sel4/patches/sel4test-blackparrot-rpc-validation.patch"
kernel_patch="$project_root/sel4/patches/sel4-blackparrot-rpc-kernel.patch"

command -v cmake >/dev/null || { echo "cmake is not on PATH" >&2; exit 1; }
command -v ninja >/dev/null || { echo "ninja is not on PATH" >&2; exit 1; }

"$script_dir/materialize_sel4test_ipc_baseline.sh" "$checkout"
"$script_dir/materialize_blackparrot_platform.sh" "$checkout"

apply_patch_once()
{
    repository=$1
    patch=$2
    description=$3
    if git -C "$repository" apply --reverse --check "$patch" 2>/dev/null; then
        return
    fi
    if git -C "$repository" apply --check "$patch"; then
        git -C "$repository" apply "$patch"
        return
    fi
    echo "cannot apply $description" >&2
    exit 1
}

apply_patch_once "$checkout/kernel" "$kernel_patch" \
    "BlackParrot protected-RPC kernel patch"
apply_patch_once "$checkout/projects/sel4test" "$validation_patch" \
    "BlackParrot RPC validation patch"

if [ "$rpc_network" = ON ]; then
    "$script_dir/materialize_network_workload.sh" "$checkout"
fi

mkdir -p "$build_dir"
build_dir=$(realpath "$build_dir")
(
    cd "$build_dir"
    "$checkout/init-build.sh" \
        -DCROSS_COMPILER_PREFIX="${SEL4_CROSS_PREFIX:-}" \
        -DPLATFORM=blackparrot \
        -DKernelSel4Arch=riscv64 \
        -DSIMULATION=ON \
        -DRELEASE=ON \
        -DKernelFastpath=ON \
        ${SEL4_EXTRA_CMAKE_FLAGS:-} \
        -DKernelBlackParrotTestFinish=ON \
        -DSel4testRpcOnly=ON \
        -DSel4testRpcNetwork="$rpc_network" \
        -DSel4testRpcNetworkDirectReference="${SEL4_NETWORK_DIRECT_REFERENCE:-OFF}" \
        -DSel4testRpcNetworkFixedOnly="${SEL4_NETWORK_FIXED_ONLY:-OFF}" \
        -DSel4testRpcSmoke="$rpc_smoke" \
        -DSel4testRpcFaultInjection="$rpc_fault_injection" \
        -DSel4testRpcPrinting=ON \
        -DLibSel4MuslcSysMorecoreBytes=65536 \
        -DLibSel4TestPrinterRegex="$printer_regex"
)

echo "configured BlackParrot protected-RPC build in $build_dir"
