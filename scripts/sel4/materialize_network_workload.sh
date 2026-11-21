#!/bin/sh
# Add the network workload overlay after the normal pinned RPC validation glue.
set -eu
test "$#" -eq 1 || { echo "usage: $0 SEL4_CHECKOUT" >&2; exit 2; }
checkout=$(realpath "$1")
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
tests="$checkout/projects/sel4test/apps/sel4test-tests/src/tests"
patch="$root/sel4/patches/sel4test-rpc-network.patch"
for name in sel4_rpc_network_test.c sel4_rpc_network_service.c \
            sel4_rpc_network_service.h sel4_rpc_network_server.c \
            sel4_rpc_network.cmake sel4_rpc_network_direct_test.c \
            sel4_rpc_network_direct_server.c; do
    ln -sfn "$root/sel4/sel4test/$name" "$tests/$name"
done
if git -C "$checkout/projects/sel4test" apply --reverse --check "$patch" 2>/dev/null; then
    :
elif git -C "$checkout/projects/sel4test" apply --check "$patch"; then
    git -C "$checkout/projects/sel4test" apply "$patch"
else
    echo "cannot apply network workload overlay to pinned RPC validation" >&2
    exit 1
fi
echo "materialized lwIP network workload in $checkout"
