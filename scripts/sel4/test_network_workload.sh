#!/bin/sh
# Verify pinned upstream bytes, then execute real packet operations on the host.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
build=${NETWORK_HOST_BUILD_DIR:-/dev/shm/sel4-network-host}
mkdir -p "$build"
python3 - "$root/sel4/workloads/vendor/lwip" <<'PY'
import hashlib, json, pathlib, sys
root = pathlib.Path(sys.argv[1])
manifest = json.loads((root / 'manifest.json').read_text())
for name, expected in manifest['sha256'].items():
    if hashlib.sha256((root / name).read_bytes()).hexdigest() != expected:
        raise SystemExit('changed upstream file: ' + name)
print('LWIP_VENDOR_PASS commit=' + manifest['commit'])
PY
lwip="$root/sel4/workloads/vendor/lwip/src"
set --
for name in def inet_chksum init ip mem memp netif pbuf udp; do
    set -- "$@" "$lwip/core/$name.c"
done
set -- "$@" "$lwip/core/ipv4/ip4.c" "$lwip/core/ipv4/ip4_addr.c"
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror ${CFLAGS:-} \
    -I"$root/sel4/workloads/lwip_udp" -I"$lwip/include" \
    "$root/sel4/tests/lwip_udp_workload_test.c" \
    "$root/sel4/workloads/lwip_udp/workload.c" "$@" \
    -o "$build/lwip_udp_workload_test"
"$build/lwip_udp_workload_test"
