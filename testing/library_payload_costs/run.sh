#!/usr/bin/env bash
# Count explicit libc memory operations in the common runtime translation unit.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
cd "$here/../../software"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
make -s -f Makefile.runtime BUILD="$build" libraries >&2
cc -std=c11 -O2 -Iinclude -include "$here/count.h" -c runtime/prpc.c -o "$build/core.o"
for operation in counted_copy counted_move counted_clear; do
    nm -u "$build/core.o" | grep -Fw "$operation" >/dev/null
done
cc -std=c11 -O2 -Iinclude -Itests -rdynamic "$here/measure.c" "$build/core.o" \
   tests/library_workloads.c tests/library_fixtures.c -ldl -o "$build/measure"
echo 'layout,case,calls,input_bytes,output_bytes,copy_bytes,move_bytes,clear_bytes'
libs=(json lz4 blake2 zlib)
for layout in input-first output-first; do
    for id in "${!libs[@]}"; do
        "$build/measure" "$id" "$build/${libs[id]}-plugin.so" "$layout"
    done
done
