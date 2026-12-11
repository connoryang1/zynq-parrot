#!/bin/sh
set -eu
root=$1
out=$2
port="$root/sel4/workloads/lwip_udp"
src="$root/sel4/workloads/vendor/lwip/src"
set -- "$port/workload.c" "$src/core/ipv4/ip4.c" "$src/core/ipv4/ip4_addr.c"
for name in def inet_chksum init ip mem memp netif pbuf udp; do
    set -- "$@" "$src/core/$name.c"
done
cc -O2 -std=c11 -fPIC -shared -I"$port" -I"$src/include" "$@" -o "$out"
