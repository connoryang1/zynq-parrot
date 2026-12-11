#!/usr/bin/env bash
set -eu
here=$(realpath "$(dirname "$0")")
root=$(git -C "$here" rev-parse --show-toplevel)
out=$(realpath -m "${1:?supply output directory}")
tool="${ZP_INSTALL_DIR:?supply toolchain directory}/bin/riscv64-unknown-elf"
bash "$here/../build.sh" "$out" --include-leaf
git -C "$root" show 1d6b97104af175bb1e58ac50b7488c0e48235ec5:software/vendor/jsmn/jsmn.h > "$out/jsmn.h"
parser_source="$here/parse.c"
if [[ ${2:-} == --catalog ]]; then
    parser_source="$here/catalog/parse.c"
    git -C "$root" show 1d6b97104af175bb1e58ac50b7488c0e48235ec5:software/applications/event_report/events.ndjson > "$out/events.ndjson"
    python3 "$here/catalog/fixture.py" "$out/events.ndjson" > "$out/catalog.h"
fi
"$tool-gcc" -Os -fno-builtin -fno-jump-tables -msmall-data-limit=0 -nostdlib \
    -I"$out" -Wl,-T,"$here/page.ld" "$parser_source" -o "$out/parser.elf"
"$tool-objcopy" -O binary -j .parser "$out/parser.elf" "$out/parser.bin"
python3 - "$out" <<'PY'
from pathlib import Path
import sys
out = Path(sys.argv[1])
code = (out / "parser.bin").read_bytes()
if not 0 < len(code) <= 4096:
    raise ValueError("invalid parser page size")
(out / "parser_page.h").write_text(
    "static const unsigned char parser_page[4096] __attribute__((aligned(4096))) = {"
    + ",".join(map(str, code)) + "};\n")
PY
crt="$root/logs/context-switch-drain-interlock-20261007/board-collateral/crt/dramfs_integer_crt0.o"
for base in leaf leaf_monitor; do
    name=json_$base
    patch -o "$out/$name.c" "$out/$base.c" < "$here/$base.patch"
    if [[ ${2:-} == --catalog ]]; then
        patch -o "$out/catalog_$base.c" "$out/$name.c" < "$here/catalog/$base.patch"
        name=catalog_$base
    fi
    "$tool-gcc" -O2 -ffunction-sections -fdata-sections -nostartfiles "$crt" -Wl,--gc-sections \
        --specs=dramfs.specs --specs=perch.specs -I"$root/sel4/internal" -DBP_FPGA_PROGRAM \
        -DBP_NUM_THREADS=2 -DBP_NUM_CONTEXTS=4 "$out/$name.c" -o "$out/$name.elf"
    "$tool-objcopy" -O verilog "$out/$name.elf" "$out/$name.mem"
    sed -i 's/^@8/@0/' "$out/$name.mem"
    python3 "${NBF_TOOL:?supply nbf.py}" --skip_zeros --keep_mem_zeros --config \
        --mem "$out/$name.mem" --ncpus 1 > "$out/$name.nbf"
done
