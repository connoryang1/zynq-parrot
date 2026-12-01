#!/bin/bash
# Build a Linux NBF whose OpenSBI carries a given kernel code table
# (icache_prefix.h) for a given kernel tree. Reuses /run/user/1001/osbi
# (base.dtb and an OpenSBI source copy with the timer64 fix in source).
# Usage: tools/make_prefix_nbf.sh <linux-tree-with-vmlinux> <icache_prefix.h> <out.nbf>
set -euo pipefail
K=$1; H=$2; OUT=$3; O=/run/user/1001/osbi; T=$(cd "$(dirname "$0")" && pwd)
P=/home/coyang/zynq-parrot/import/black-parrot-sdk/linux/work/buildroot/host/bin/riscv64-linux-
X=/home/jhumphri/black-parrot-sdk/install/bin/riscv64-unknown-linux-gnu-
BASE=24034304   # accepted kernel29 payload size (splice keeps it)
grep -q "u64 \*mtime" $O/src/platform/generic/blackparrot/platform.c || { echo "timer64 fix missing in $O/src"; exit 1; }
cp "$H" $O/src/platform/generic/blackparrot/icache_prefix.h
W=$(mktemp -d $O/b.XXXX); trap 'rm -rf "$W"' EXIT
${P}strip -o $W/vml.stripped "$K/vmlinux"; ${P}objcopy -O binary $W/vml.stripped $W/vml.bin
s=$(stat -c %s $W/vml.bin); [ "$s" -le $BASE ] || { echo "kernel too large ($s)"; exit 1; }
make -C $O/src O=$W/fw CROSS_COMPILE=$X PLATFORM=generic/blackparrot PLATFORM_FDT_PATH=$O/base.dtb \
  PLATFORM_ADDITIONAL_CFLAGS="-std=gnu17 -DPLATFORM_HART_COUNT=1" FW_PAYLOAD=y PAYLOAD_PATH=$W/vml.bin -j8 > $W/build.log 2>&1 \
  || { tail -20 $W/build.log; exit 1; }
truncate -s $BASE $W/vml.bin
cp $W/fw/platform/generic/blackparrot/firmware/fw_payload.elf "${OUT%.nbf}.fw.elf"
python3 -B $T/make_fw_nbf.py $W/fw/platform/generic/blackparrot/firmware/fw_payload.elf $W/vml.bin "$OUT" | tail -1
sha256sum "$OUT"
