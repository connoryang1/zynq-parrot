#!/bin/bash
# kernel_trial.sh <tag> <base-table.h> <package.b64> <session-prefix> [extra --case ...]
#
# One kernel experiment on the board, end to end: build vmlinux from the
# scratch kernel tree ($KTREE), remap <base-table.h> to the new System.map,
# run one 12/12 +kl cell to measure this build's own kernel code table (the
# table is layout-specific), rebuild the NBF with the fresh table, then run
# the standard cells (plus any extra --case args) and print the summary.
# Artifacts: $A/<tag>.nbf, $A/<tag>-fresh.nbf, $A/maps/<tag>.System.map,
# prefix-<session-prefix>-fresh.h, sessions <session-prefix> and <session-prefix>-f.
set -o pipefail
T=$1 BASE=$2 PKG=$3 SP=$4; shift 4
R=$(cd "$(dirname "$0")/.." && pwd)
: "${KTREE:?set KTREE to the kernel tree}" "${ELF:?set ELF to the benchmark}"
A=${A:-/home/coyang/kernel29-artifacts-restored}
G=/home/coyang/zynq-parrot/import/black-parrot-sdk/linux/work/buildroot/host/bin/riscv64-linux
CTRL=${CTRL:-/home/coyang/fpga-artifacts/miss-log-20261130/control-program}
cd $KTREE && make ARCH=riscv CROSS_COMPILE=$G- BR_BINARIES_DIR=$A -j32 vmlinux 2>&1 | grep -E 'error|warning: ' | head
find $KTREE/kernel $KTREE/arch/riscv -name '*.[chS]' -newer $KTREE/vmlinux | grep -q . && { echo BUILD_FAIL; exit 1; }
cp System.map $A/maps/$T.System.map
cd $R
python3 -B tools/remap_prefix.py $BASE $A/maps/$T.System.map prefix-$T.h | tail -1
tools/make_prefix_nbf.sh $KTREE prefix-$T.h $A/$T.nbf 2>&1 | tail -1 || exit 1
run() { BP_CTRL_NEW=$CTRL tools/board_session_retry.sh --package $PKG --nbf $1 --elf $ELF --runtime-ms 4200000 --out $2 "${@:3}" 2>&1 | tail -1; }
run $A/$T.nbf $SP --case '48 4 8 12 12 scan scan sdrain+kl+sym+th256' & B=$!; tools/panic_watch.sh $B $SP; wait $B
python3 -B tools/gen_measured_prefix.py $SP $A/maps/$T.System.map prefix-$SP-fresh.h 380 0.2 | tail -1
tools/make_prefix_nbf.sh $KTREE prefix-$SP-fresh.h $A/$T-fresh.nbf 2>&1 | tail -1 || exit 1
run $A/$T-fresh.nbf $SP-f --case '48 4 8 12 12 scan scan sdrain+kl+sym+th256' --case '48 4 8 12 12 scan scan sdrain+kd+sym+th256' \
  --case '48 4 8 8 8 scan scan sdrain+kl+sym+th256' --case '48 4 8 1 1 scan scan base' "$@" & B=$!; tools/panic_watch.sh $B $SP-f; wait $B
for d in $SP $SP-f; do echo "== $d"
  tr -d '\r' < $d/console.log | grep -a -E 'BPKL' | sed -E 's/^\[[ 0-9.]+\] //' | sort | uniq -c | head -4
  python3 -B tools/replayfp_summary.py $d | grep -v '^MISSLOG' | grep -E ' e2e|on=1 n=' | grep -v 'n=[0-9] whole' | cut -c1-260 | sort -u
  tr -d '\r' < $d/console.log | grep -a -E 'errant|FREEZE|Oops|Kernel panic' | head -4; done
