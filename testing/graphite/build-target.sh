#!/usr/bin/env bash
set -eu -o pipefail
# Environment points to the pinned library builds, paired host oracle, and FPGA CRT.
: "${GRAPHITE_SRC:?}" "${GRAPHITE_SOFT_LIB:?}" "${RV_PREFIX:?}" "${FONT:?}" "${TEXT:?}" "${GLYPHS:?}" "${CRT:?}" "${NBF_PY:?}"
out=$(realpath -m "${1:?output directory}")
mkdir -p "$out"
cd "$(dirname "$0")"
here=$PWD
top=$(realpath ../..)
install=${ZP_INSTALL_DIR:-/home/coyang/zynq-parrot/install}
native=$install/bin/riscv64-unknown-elf
flags=(-march=rv64im_zicsr -mabi=lp64 -O2 -mcmodel=medany -msmall-data-limit=0 -mno-relax
       -ffunction-sections -fdata-sections -DPRPC_LARGE_IMAGES -DPRPC_CALLBACK_LIMIT=64
       -DPRPC_DATA_SIZE=16384 -I"$top/software/include" -I"$GRAPHITE_SRC/include" -I"$here")
if [[ "${PROFILE_CALLBACKS:-0}" == 1 ]]; then flags+=(-DGRAPHITE_PROFILE_CALLBACKS); fi
runtime=("$top/software/runtime/prpc.c" "$top/software/runtime/prpc_blackparrot.c")
link=(-nostartfiles -Wl,--gc-sections,--no-relax,--defsym,IMAGE_LIMIT=0x80000 -T"$top/testing/prpc_target.ld")
python3 - "$out/assets.S" "$FONT" "$TEXT" "$GLYPHS" <<'PY'
from pathlib import Path
import sys
with open(sys.argv[1], 'w') as f:
    print('.section .rodata.graphite_assets,"a",@progbits',file=f)
    for name,end,path in zip(('font_bytes','paragraph','expected'),('font_end','paragraph_end','expected_end'),sys.argv[2:]):
        path=str(Path(path).resolve())
        if '"' in path or '\n' in path: raise ValueError(path)
        print(f'.balign 4\n.global {name}, {end}\n{name}:\n.incbin "{path}"\n{end}:',file=f)
PY
"$RV_PREFIX-gcc" "${flags[@]}" "${link[@]}" -Wl,--defsym,IMAGE_BASE=0x10000 -o "$out/client.elf" \
    client.c shape_reply.c font.c "$out/assets.S" "${runtime[@]}" -lc -lgcc
"$RV_PREFIX-gcc" "${flags[@]}" "${link[@]}" -DPRPC_BLACKPARROT_EXTERNAL_BINDING -Wl,--defsym,IMAGE_BASE=0x90000 \
    -o "$out/server.elf" server.c shape.c heap.c "${runtime[@]}" "$top/software/runtime/prpc_blackparrot_entry.S" \
    "$GRAPHITE_SOFT_LIB" -Wl,--start-group -lc -lm -lgcc -lnosys -Wl,--end-group
for side in client server; do "$RV_PREFIX-objcopy" -O binary "$out/$side.elf" "$out/$side.bin"; done
python3 ../prpc_image_metadata.py "$out" "$RV_PREFIX-nm"
"$native-gcc" -O2 -I"$top/software/include" -I"$install/riscv64-unknown-elf/include" -I"$out" \
    --specs="$install/riscv64-unknown-elf/lib/dramfs.specs" --specs="$install/riscv64-unknown-elf/lib/perch.specs" \
    -DNUM_THREADS=2 -DBP_NUM_THREADS=2 -DBP_NUM_CONTEXTS="${CONTEXTS:-4}" -DBP_FPGA_PROGRAM \
    -DPRPC_WORKLOAD_TEST -DPRPC_GRAPHITE_TEST -DPRPC_LARGE_IMAGES -nostartfiles -o "$out/graphite.riscv" \
    "$CRT" ../mt_protected_library_runtime_test.c "$out/images.S"
"$native-objcopy" -O verilog "$out/graphite.riscv" "$out/graphite.mem"
sed -i 's/^@8/@0/' "$out/graphite.mem"
python3 "$NBF_PY" --skip_zeros --keep_mem_zeros --config --mem "$out/graphite.mem" --ncpus 1 > "$out/graphite.nbf"
