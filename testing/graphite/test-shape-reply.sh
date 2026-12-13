#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")"
: "${GRAPHITE_SRC:?set to Graphite source directory}"
dir=$(mktemp -d)
trap 'rm -rf -- "$dir"' EXIT
cc=${CC:-cc}
flags=(-std=c11 -Wall -Wextra -Werror -I. -I../../software/include -I"$GRAPHITE_SRC/include")
"$cc" "${flags[@]}" test-shape-reply.c shape_reply.c font.c -o "$dir/count"
"$dir/count"
if "$cc" "${flags[@]}" -DOMIT_CHECK -fsyntax-only test-shape-reply.c 2>"$dir/error"; then
    echo 'Unchecked count unexpectedly compiled' >&2
    exit 1
fi
echo 'PASS: checked reply, glyph data and font callbacks; unchecked conversion fails to compile.'
if [[ -n "${GRAPHITE_NATIVE_SHARED_LIB:-}" ]]; then
    lib=$(realpath "$GRAPHITE_NATIVE_SHARED_LIB")
    "$cc" "${flags[@]}" shape.c test-utf16.c "$lib" -Wl,-rpath,"$(dirname "$lib")" -o "$dir/utf16"
    "$dir/utf16" "$GRAPHITE_SRC/tests/fonts/charis_r_gr.ttf"
fi
