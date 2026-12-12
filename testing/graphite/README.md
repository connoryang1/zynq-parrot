# Shaping a Burmese paragraph across two isolation boundaries

Both backends run upstream Graphite 1.3.15 on the same Padauk font at 24 pixels. A single request submits the same 747 Unicode characters as one UTF-16 segment and returns all 739 glyph IDs and their x/y origins (8,868 bytes). The host compares every output byte to a separately generated native oracle on every iteration. This experiment times the library interface, which differs from a Firefox page layout with line breaking and painting.

The font belongs to the caller. Each backend looks up a table by tag through a registered callback. The FPGA has a 32 KiB transfer window and the benchmark permits up to 64 callbacks per operation. The browser-style RLBox comparator allocates each complete table in sandbox memory from the host callback, copies it once and registers a release callback. A second RLBox configuration uses the same 32 KiB chunks as the hardware runtime. A persistent font face retains its tables across calls. The FPGA implementation uses a bounded shared transfer window, a private worker heap and the software floating-point implementation for the integer-only board. The RLBox implementation uses the upstream wasm2c sandbox, its registered callback API, checked sandbox memory copies and the same shaped-text adapter.

## Reproduce

Use a separate build directory and the following inputs.

| Component | Revision used |
| --- | --- |
| [Graphite](https://github.com/silnrsi/graphite/tree/1.3.15) | 1.3.15 |
| [RLBox](https://github.com/PLSysSec/rlbox/tree/778d4236a0d91356c9e9e5b1b0ef153e3c3a0549) | 778d4236 |
| [RLBox wasm2c backend](https://github.com/PLSysSec/rlbox_wasm2c_sandbox/tree/43e57d4ad7fa9b42d2c7fd8159b8c5b4d7da28a3) | 43e57d4a |
| WABT / WASI SDK | 1.0.42 / 25.0 |
| FPGA native cross-compiler | xPack RISC-V GCC 15.2.0-1, RV64IM soft float |
| Linux RV64 cross-compiler | Zig 0.14.1, integer RV64 Linux musl |
| Padauk-Regular.ttf SHA-256 | 7524dc12dac6d94a8289b77d594b5f96927761cdb9d8a6bafde3e8feb0667957 |
| Native output SHA-256 | 741bc14b3109b58c61f66c970d898ffc17b04edb92f658373e9089586bb53aa2 |

1. Set `GRAPHITE_SRC` to the library source, `RV_PREFIX` to the xPack tool prefix ending in `riscv-none-elf`, and `WASI_SDK` to the SDK root. Run `build-libraries.sh "$BUILD"`.
2. Set `FONT` to the installed Padauk-Regular.ttf and set `TEXT` and `GLYPHS` to new output paths. Run `python3 prepare-text.py "$TEXT"`. Compile `reference.c`, `shape.c` and `font.c` with the host C compiler, `-O2 -I"$GRAPHITE_SRC/include" "$BUILD/build-native/src/libgraphite2.a" -lstdc++ -lm`. Run the resulting program with arguments `"$FONT" "$TEXT" "$GLYPHS"`.
3. Set `GRAPHITE_SOFT_LIB="$BUILD/build-soft/src/libgraphite2.a"`, `CRT` to the integer crt object emitted by the project's `testing/build_library_board_images.py`, and `NBF_PY` to BlackParrot's `bp_common/software/py/nbf.py`. Run `build-target.sh "$BUILD/target"`. An optional separate build with `PROFILE_CALLBACKS=1` records the sum of cycles from requesting a table chunk to resuming the worker, including the host lookup and copy.
4. Set `GRAPHITE_WASM_LIB="$BUILD/build-wasm/src/libgraphite2.a"`, `RLBOX`, `RLBOX_WASM2C` and `WABT` to their source or release roots, `ZIG` to the compiler executable and `ASSETS="$BUILD/target/assets.S"`. Run `build-rlbox.sh "$BUILD/rlbox"`. Use the environment setting `BROWSER_TABLES=1` to reproduce the browser-style callback configuration and a separate build directory for the chunked control. The desktop executable takes the same font, text and oracle file arguments. The static RV64 executable embeds all three.
5. Use the shared board lock for each whole session. Run the protected NBF via `clocked-board.py` with the seL4 board harness, output directory, R3 package, bitstream SHA and NBFs. Boot the stock Linux 6.6 image on the same R3 bitstream for RLBox. The Linux board harness can verify an embedded ELF at `/tmp/fgbg` or transfer the same ELF over the console. A successful RLBox repetition ends with `GRAPHITE_RLBOX_PASS`. Each path opens a fresh face, measures one first call and 20 warm calls, verifies every glyph and closes the face.

The desktop Firefox paragraph timings and the original SIL sample source are documented in the [browser experiment](https://github.com/connoryang1/zynq-parrot/tree/64419a007/paper/experiments/firefox-graphite).

Firefox implements its whole-table allocation, copy and release in [gfxFontEntryCallbacks](https://github.com/mozilla-firefox/firefox/blob/FIREFOX_162_0_RELEASE/gfx/thebes/gfxFontEntry.cpp#L586-L623). The benchmark uses the same callback pattern with a file-backed font table directory. Both services use Graphite’s internal glyph advances and shape a single segment.
