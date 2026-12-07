#!/bin/bash
# Build a board NBF for a configurable benchmark and patch its config word.
#   testing/make_board_nbf.sh <elf> <config-symbol> <config-value> <out.nbf>
# Matches the black-parrot-example collateral flow (objcopy verilog, nbf.py
# --skip_zeros --config --debug) and overlays the 8-byte config value the
# simulator would patch at load time.
set -eu
elf=$1 sym=$2 value=$3 out=$4
top=$(cd "$(dirname "$0")/.." && pwd)
bin=$top/install/bin
work=$(mktemp -d /dev/shm/board-nbf.XXXXXX)
"$bin/riscv64-unknown-elf-objcopy" -O verilog "$elf" "$work/prog.mem"
sed -i "s/@8/@0/g" "$work/prog.mem"
python3 "$top/import/black-parrot/bp_common/software/py/nbf.py" \
  --skip_zeros --config --debug --mem "$work/prog.mem" --ncpus 1 > "$work/prog.nbf"
addr=$("$bin/riscv64-unknown-elf-nm" -n "$elf" | awk -v s="$sym" '$3 == s { print "0x" $1; exit }')
[ -n "$addr" ] || { echo "symbol $sym not found" >&2; exit 1; }
python3 -c "import struct,sys; sys.stdout.buffer.write(struct.pack('<Q', int(sys.argv[1], 0)))" "$value" > "$work/config.bin"
python3 "$top/codex-skills/bp-fpga-synthesis/scripts/patch_nbf_bytes.py" \
  "$work/prog.nbf" "$out" --patch "$addr:$work/config.bin"
rm -rf "$work"
echo "$out $(sha256sum "$out" | cut -c1-16) $sym@$addr=$value"
