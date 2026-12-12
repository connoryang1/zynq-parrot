#!/usr/bin/env bash
# Build the same upstream Graphite tree for the host, integer FPGA and WebAssembly.
set -eu -o pipefail
: "${GRAPHITE_SRC:?}" "${RV_PREFIX:?}" "${WASI_SDK:?}"
out=$(realpath -m "${1:?output directory}")
flags="-march=rv64im -mabi=lp64 -msmall-data-limit=0 -mcmodel=medany"
for arch in native soft wasm; do
    case "$arch" in
        native) args=() ;;
        soft) args=(-DCMAKE_SYSTEM_NAME=Generic "-DCMAKE_C_COMPILER=$RV_PREFIX-gcc"
                    "-DCMAKE_CXX_COMPILER=$RV_PREFIX-g++" "-DCMAKE_C_FLAGS=$flags"
                    "-DCMAKE_CXX_FLAGS=$flags -fno-exceptions -fno-rtti") ;;
        wasm) args=("-DCMAKE_TOOLCHAIN_FILE=$WASI_SDK/share/cmake/wasi-sdk.cmake"
                    "-DCMAKE_CXX_FLAGS=-fno-exceptions -fno-rtti") ;;
    esac
    cmake -S "$GRAPHITE_SRC" -B "$out/build-$arch" "${args[@]}" \
        -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY -DCMAKE_BUILD_TYPE=Release \
        "-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG -ffunction-sections -fdata-sections" \
        -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF -DGRAPHITE2_NFILEFACE=ON
    cmake --build "$out/build-$arch" --target graphite2 -j6
done
