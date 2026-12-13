#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")"
: "${GRAPHITE_SRC:?set to Graphite source directory}"
dir=$(mktemp -d)
trap 'rm -rf -- "$dir"' EXIT
cc=${CC:-cc}
flags=(-std=c11 -Wall -Wextra -Werror -I. -I../../software/include -I"$GRAPHITE_SRC/include")
cat > "$dir/count.c" <<'C'
#include "shape_reply.h"
#include <assert.h>
int main(void)
{
    size_t n, capacity = 760 * sizeof(glyph);
    graphite_shape_reply reply = {.count = {760}, .output_bytes = capacity};
#ifdef OMIT_CHECK
    unsigned unchecked = reply.count;
    (void)unchecked;
#endif
    assert(graphite_verify_count(reply, capacity, &n) && n == 760);
    reply.count.unverified = 761;
    reply.output_bytes = 761 * sizeof(glyph);
    assert(!graphite_verify_count(reply, capacity, &n) && n == 0);
    reply.output_bytes = capacity;
    assert(!graphite_verify_count(reply, capacity, &n));
    reply.count.unverified = UINT64_MAX;
    assert(!graphite_verify_count(reply, capacity, &n));
    return 0;
}
C
"$cc" "${flags[@]}" "$dir/count.c" -o "$dir/count"
"$dir/count"
if "$cc" "${flags[@]}" -DOMIT_CHECK -fsyntax-only "$dir/count.c" 2>"$dir/error"; then
    echo 'Unchecked count unexpectedly compiled' >&2
    exit 1
fi
echo 'PASS: unchecked count fails to compile; 760 accepted; 761 and inconsistent lengths rejected.'
