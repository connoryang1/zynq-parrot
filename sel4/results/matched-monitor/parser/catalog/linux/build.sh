#!/usr/bin/env bash
# Build the native Linux control and (if requested) the BlackParrot Linux guest.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(git -C "$here" rev-parse --show-toplevel)
out=$(realpath -m "${1:?supply output directory}")
mode=${2:-host}
mkdir -p "$out"
cd "$out"
revision=1d6b97104af175bb1e58ac50b7488c0e48235ec5
git -C "$root" show "$revision:software/vendor/jsmn/jsmn.h" > jsmn.h
git -C "$root" show "$revision:software/applications/event_report/events.ndjson" > events.ndjson
python3 "$here/../fixture.py" events.ndjson > catalog.h
flags=(-std=c11 -O2 -Wall -Wextra -Werror -I.)
case "$mode" in
    host)
        "${CC:-cc}" "${flags[@]}" "$here/bench.c" "$here/../parse.c" -o catalog
        ;;
    blackparrot)
        bare=${ZP_INSTALL_DIR:?supply bare-metal toolchain directory}/bin/riscv64-unknown-elf
        linux=${LINUX_CROSS:?supply Linux toolchain prefix, including its trailing hyphen}
        "$bare-gcc" -Os -fno-builtin -fno-jump-tables -msmall-data-limit=0 -nostdlib \
            -I. -Wl,-T,"$here/../../page.ld" "$here/../parse.c" -o parser.elf
        "$bare-objcopy" -O binary -j .parser parser.elf parser.bin
        sha256sum -c <<< '488737efecf73634cbb0b06226fca6d5932aa7c6fe217047081563dc005df91b  parser.bin'
        "${linux}gcc" "${flags[@]}" -DBLACKPARROT -no-pie -Wl,--section-start,.catalog_parser=0x70000 \
            "$here/bench.c" "$here/page.S" -o catalog
        "${linux}strip" catalog
        "${linux}objcopy" -O binary -j .catalog_parser catalog linked-parser.bin
        cmp parser.bin linked-parser.bin
        ;;
    *) echo 'expected host or blackparrot' >&2; exit 2 ;;
esac
