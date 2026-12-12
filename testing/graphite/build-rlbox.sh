#!/usr/bin/env bash
# Produce a desktop harness and a static, integer-only, same-workload Linux ELF.
set -eu -o pipefail
: "${GRAPHITE_SRC:?}" "${GRAPHITE_WASM_LIB:?}" "${RLBOX:?}" "${RLBOX_WASM2C:?}"
: "${WASI_SDK:?}" "${WABT:?}" "${ZIG:?}" "${ASSETS:?from build-target.sh}"
here=$(cd "$(dirname "$0")" && pwd)
out=$(realpath -m "${1:?output directory}")
mkdir -p "$out"
variant=()
if [[ "${BROWSER_TABLES:-0}" == 1 ]]; then variant+=(-DGRAPHITE_BROWSER_TABLES); fi
"$WASI_SDK/bin/clang" -O2 "${variant[@]}" -I"$GRAPHITE_SRC/include" \
    -Wl,--export-all,--no-entry,--growable-table,--stack-first,-z,stack-size=131072,--import-memory,--import-table \
    "$RLBOX_WASM2C/c_src/wasm2c_sandbox_wrapper.c" "$here/wasm_service.c" "$here/shape.c" \
    "$GRAPHITE_WASM_LIB" -o "$out/graphite.wasm"
"${WASM2C:-$WABT/bin/wasm2c}" -n graphite -o "$out/graphite.c" "$out/graphite.wasm"
for arch in host rv; do
    mkdir -p "$out/$arch"
    c=(gcc); cpp=(g++); extra=(); objects=()
    if [[ "$arch" == rv ]]; then
        target=(-target riscv64-linux-musl -mcpu=baseline_rv64-c-d-f+m+a)
        c=("$ZIG" cc "${target[@]}"); cpp=("$ZIG" c++ "${target[@]}")
        "${c[@]}" -c "$ASSETS" -o "$out/$arch/assets.o"
        objects+=("$out/$arch/assets.o")
        extra=(-static -DGRAPHITE_EMBEDDED -s)
    fi
    includes=(-I"$out" -I"$WABT/include" -I"$WABT/share/wabt/wasm2c" -I"$RLBOX_WASM2C/include"
              -I"$RLBOX/code/include" -DWASM_RT_USE_MMAP=1)
    for src in "$out/graphite.c" "$WABT/share/wabt/wasm2c/wasm-rt-impl.c" \
               "$WABT/share/wabt/wasm2c/wasm-rt-mem-impl.c" "$RLBOX_WASM2C/src/wasm2c_rt_minwasi.c" \
               "$RLBOX_WASM2C/src/wasm2c_rt_mem.c" "$here/font.c"; do
        obj="$out/$arch/$(basename "$src").o"
        "${c[@]}" -O2 "${includes[@]}" -c "$src" -o "$obj"
        objects+=("$obj")
    done
    "${cpp[@]}" -O2 "${includes[@]}" -std=c++17 "${variant[@]}" "${extra[@]}" "$here/rlbox_bench.cpp" \
        "${objects[@]}" -pthread -ldl -lm -o "$out/$arch/bench"
done
