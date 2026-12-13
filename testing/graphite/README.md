# Shaping a Burmese paragraph across two isolation boundaries

Both backends run upstream Graphite 1.3.15 on the same Padauk font at 24 pixels. A single request submits the same 747 Unicode characters as one UTF-16 segment and returns all 739 glyph IDs and their x/y origins (8,868 bytes). The host compares every output byte to a separately generated native oracle on every iteration. This experiment times the library interface, which differs from a Firefox page layout with line breaking and painting.

The font belongs to the caller. Each backend looks up a table by tag through a registered callback. The FPGA has a 32 KiB transfer window and the benchmark permits up to 64 callbacks per operation. The browser-style RLBox comparator allocates each complete table in sandbox memory from the host callback, copies it once and registers a release callback. A second RLBox configuration uses the same 32 KiB chunks as the hardware runtime. A persistent font face retains its tables across calls. The FPGA implementation uses a bounded shared transfer window, a private worker heap and the software floating-point implementation for the integer-only board. The RLBox implementation uses the upstream wasm2c sandbox, its registered callback API, checked sandbox memory copies and the same shaped-text adapter.

## FPGA result

Protected RPC shaped the warm paragraph in **419 ms** and the Firefox-style RLBox backend took **1,307 ms**, a **3.12× speedup** on the same 20 MHz BlackParrot. Every timed run returned the same 739 glyphs and positions. Run `python3 summarize.py` to check the retained guest transcripts and reproduce these numbers. [Raw trials and guest output](results)

| Median on the same FPGA | Protected RPC | RLBox, Firefox-style font tables | RLBox, 32 KiB chunks |
| --- | ---: | ---: | ---: |
| Open the font after isolation is ready | 442 ms | 1,263 ms | 1,380 ms |
| First paragraph shape | 449 ms | 1,401 ms | 1,383 ms |
| Repeat paragraph shape | 419 ms | 1,307 ms | 1,295 ms |

Each cell is a median across three trials. For repeat shaping we first take the median of the 20 repeat calls within each trial. In the instrumented protected trial, 12 table lookups required 21 transfers. The worker spent 1,701,296 cycles (85.1 ms, 19.2% of opening time) between requesting a transfer and receiving its response, including the caller's table lookup and copy. No shape call fetched another font table. The browser-style RLBox trial made 12 fetch callbacks and four release callbacks during open, zero of either during shaping, and eight releases during close.

The uninstrumented timing image was built before the optional profiling report was added. Rebuilding measurement revision `154d79995` preserves the server image byte for byte. In the client the sole instruction difference is the diagnostic line number emitted on a failed close (62 in the timed image, 68 in the source). All recorded closes succeeded.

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

## Measurement boundaries

The FPGA timer is the core cycle counter. The RLBox guest uses the Linux monotonic clock. Both board sessions set and verify a 50 MHz input clock for the same 20 MHz R3 processor. On each trial, opening the font includes the actual table requests and Graphite parsing. The endpoint or sandbox already exists at that point. The RLBox transcript separately reports sandbox creation and allocation of the reusable input and output buffers. The FPGA does not time endpoint installation in this experiment.

Each shape timing starts before copying the input across the boundary and ends after publishing the glyph data to host memory. The byte-for-byte oracle check runs outside the interval. The protected runtime returns into a caller-provided output buffer. RLBox uses its checked array-copy API. The Linux runs start fresh processes in the same boot, and each protected trial starts a fresh bare-metal boot. These are timings of the two complete library implementations, including their compilers and execution environments. A speed ratio derived from them includes time spent executing native RISC-V or translated Wasm inside the library.

## Checked Graphite interface

The checked build took **425.23 ms** per warm paragraph (median of three fresh FPGA trials), up **1.42%** from the earlier 419.27 ms. Against the previously measured 1,307.29 ms browser-style RLBox median on the same R3 FPGA, the ratio is **3.07×**. This includes validation and UTF-16 handling together. All 63 paragraph calls matched 739 reference glyphs and their positions. Three additional upstream font/text pairs passed through protected RPC on the board: `general1`, `piglatin1` and `padauk1`, with 21 calls each. Reproduce the comparison with `python3 checked-board-results.py results/checked`. [Checked FPGA transcripts](results/checked)

The application receives a status and a validated glyph count. The adapter keeps the raw RPC count, service status and byte length internal. Before publishing a count, it verifies success, output capacity, exact length, every glyph ID against the selected font's `maxp` glyph count, and finite x/y origins. An error yields a zero count; callers must discard the output buffer on error. Finite coordinates can still require clipping before conversion to display coordinates. The byte-for-byte reference comparison remains a separate benchmark check.

The font callback resolves a table tag against the caller's font, validates the requested offset and writes at most the caller-supplied window capacity. An unsuccessful lookup publishes no lengths. Run `GRAPHITE_SRC=/path/to/graphite ./test-shape-reply.sh` to exercise the production adapter on the host. Set `GRAPHITE_NATIVE_SHARED_LIB` to the upstream shared-library path to also exercise the supplementary-plane input against an independent UTF-32 call. Graphite's public API takes a Unicode character count. The adapter counts characters within the supplied UTF-16 span before calling it, including surrogate pairs.

Use `python3 upstream-fixture.py "$GRAPHITE_SRC" "$REFERENCE" CASE OUT` to prepare a supported upstream fixture. The command prints the font path and writes the UTF-16 text and reference glyphs in OUT. Supply these three files to the same FPGA build used for the paragraph. The script checks upstream's glyph IDs; native Graphite provides the exact positions at the benchmark's 24-pixel size.

## Native upstream correctness tests

On x86-64 Linux, 88 of 92 registered CTest entries ran and all 88 passed, including the six text-corpus comparisons against upstream expected output. The omitted entries were two regression fixtures (`padauk7` and `underflow`) and their corresponding output comparisons. These tests exercised the upstream native build. They did not pass through either isolation backend. [CTest transcript](results/upstream-native.txt)

With FontTools 4.55.0 available to CMake's Python interpreter, configure with `-DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release`, build, and run `ctest -E '^(padauk7|underflow)(Output)?$' --output-on-failure` in the build directory.
