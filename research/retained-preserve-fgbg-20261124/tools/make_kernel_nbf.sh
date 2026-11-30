#!/bin/bash
# Package a rebuilt kernel29-line vmlinux into a bootable timer64 NBF.
# It splices the kernel binary into the accepted kernel29 NBF (same OpenSBI,
# firmware I-prefix table and memory layout), checks the splice by extracting
# it back, and applies the timer64 firmware fix used by board_session.py.
# Usage: tools/make_kernel_nbf.sh <linux-tree-with-vmlinux> <out.nbf>
set -euo pipefail
K=$1; OUT=$2
R=/home/coyang/kernel29-artifacts-restored          # base NBF + vmlinux.bin (from the board)
P=/home/coyang/zynq-parrot/import/black-parrot-sdk/linux/work/buildroot/host/bin/riscv64-linux-
LT=/home/coyang/zynq-parrot-linux-capacity/linux-tests   # splice/extract helpers
HERE=$(cd "$(dirname "$0")/.." && pwd)
W=$(mktemp -d /run/user/1001/knbf.XXXX)
trap 'rm -rf "$W"' EXIT
${P}strip -o "$W/vmlinux-stripped" "$K/vmlinux"
${P}objcopy -O binary "$W/vmlinux-stripped" "$W/vmlinux.bin"
size=$(stat -c %s "$W/vmlinux.bin"); base=$(stat -c %s "$R/vmlinux.bin")
# The splice keeps the base payload size; a smaller kernel is zero-padded
# (the tail lands in memory the kernel zeroes as BSS or frees).
if [ "$size" -lt "$base" ]; then truncate -s "$base" "$W/vmlinux.bin"; echo "padded $size -> $base"; size=$base; fi
echo "kernel bytes new=$size base=$base"
cd "$LT" && python3 -B -c "
import sys; sys.path.insert(0,'.')
from splice_linux_kernel_nbf import splice
from extract_linux_kernel_nbf import extract
from pathlib import Path
R=Path('$R'); W=Path('$W')
splice(R/'linux-retained-control29-accepted-rootfs-mem46-shell.nbf', R/'vmlinux.bin', W/'vmlinux.bin', W/'untimed.nbf', 0x80200000)
extract(W/'untimed.nbf', W/'extracted.bin', $size, 0x80200000)
assert (W/'extracted.bin').read_bytes()==(W/'vmlinux.bin').read_bytes(), 'splice check failed'
print('splice+extract OK')
"
cd "$HERE" && python3 -B -c "
import board_session as b, subprocess, sys
code=b.PATCH_RPC.replace(\"assert h.hexdigest()==%r and n==2\" % b.NBF_SHA, 'assert n==2')
subprocess.run([sys.executable,'-B','-c',code,'$W/untimed.nbf','$OUT'],check=True)
"
sha256sum "$OUT"
