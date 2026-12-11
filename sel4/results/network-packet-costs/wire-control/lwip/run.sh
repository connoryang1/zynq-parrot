#!/usr/bin/env bash
# Invoke under the shared board reservation. Writes the measured CSV to stdout.
set -euo pipefail
board=${1:?supply the reserved board SSH destination}
root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
cd "$root"
r=sel4/results/network-packet-costs/wire-control/lwip
work=$(mktemp -d)
remote=
finish() {
    rm -rf -- "$work"
    if [[ $remote =~ ^/tmp/prpc-wire\.[A-Za-z0-9]{8}$ ]]; then
        ssh -o BatchMode=yes "$board" "rm -rf -- $remote"
    fi
}
trap finish EXIT
sh "$r/build.sh" . "$work/local.so"
remote=$(ssh -o BatchMode=yes "$board" 'mktemp -d /tmp/prpc-wire.XXXXXXXX')
[[ $remote =~ ^/tmp/prpc-wire\.[A-Za-z0-9]{8}$ ]]
tar czf - sel4/workloads/lwip_udp sel4/workloads/vendor/lwip "$r/build.sh" "$r/relay.py" |
    ssh -o BatchMode=yes "$board" "cd $remote && tar xzf - && sh $r/build.sh . workload.so && cp $r/relay.py ."
PYTHONDONTWRITEBYTECODE=1 python3 "$r/measure.py" "$board" "$remote" "$work/local.so"
