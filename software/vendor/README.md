These unmodified source snapshots make the ordinary-library experiments reproducible without a network connection. Each file's upstream commit URL and SHA-256 is recorded in [manifest.json](manifest.json), and the upstream licenses are retained beside the sources.

| Library | Version or commit | Experiment |
| --- | --- | --- |
| [jsmn](https://github.com/zserge/jsmn) | v1.1.0, `fdcef3ebf886fa210d14956d3c068a653e76a24e` | Length-bounded JSON parsing; private reusable token storage |
| [LZ4](https://github.com/lz4/lz4) | v1.10.0, `ebb370ca83af193212df4dcbadcc5d87bc0de2f0` | Safe block decoding; produced output length |
| [BLAKE2 reference](https://github.com/BLAKE2/BLAKE2) | `ed1974ea83433eba7b2d95c5dcd9ac33cb847913` | Unkeyed one-shot and incremental BLAKE2s |
| [zlib](https://github.com/madler/zlib) | v1.3.1, `51b7f2abdade71cd9bb0e7a373ef2610ec6f9daf` | Streaming zlib decode with private allocator callbacks |

The adapters live in `software/examples/libraries/`. They do not modify upstream library code. The zlib build selects upstream `Z_SOLO` and `NO_GZIP` options because the service accepts zlib streams and supplies its own allocator. The LZ4 build selects the upstream freestanding interface with standard memory functions. No dictionary, compression level, algorithm, or input-specific fast path is tuned inside the runtime.

Fixture generation runs outside the timed operations. `testing/make_library_fixtures.py` uses Python JSON and hashlib oracles, exact original decode bytes, and upstream LZ4 compression to generate deterministic inputs; source/data hashes are retained with results. Local allocator and library callbacks remain inside the isolated domain and do not require a cross-domain callback mechanism.

## Library-specific porting work

All 24 files listed in the manifest, including headers and licenses, matched both their recorded SHA-256 and the bytes at their pinned upstream URLs when rechecked. Each operation adapter implements the same C plugin interface. Its main job is to describe which buffers cross the boundary and which state remains private.

| Adapter | C source lines | Work the adapter performs |
| --- | ---: | --- |
| [LZ4 block decoder](../examples/libraries/lz4_plugin.c) | 20 | Passes bounded input and output spans and returns the produced prefix. Each call is independent. |
| [BLAKE2s](../examples/libraries/blake2_plugin.c) | 30 | Keeps incremental digest state private across reset, update and final calls. Also exposes a one-shot operation. |
| [jsmn parser](../examples/libraries/json_plugin.c) | 35 | Allocates and reuses a private token array and returns a scalar summary of the parse. |
| [zlib stream decoder](../examples/libraries/zlib_plugin.c) | 52 | Provides local allocator callbacks, tracks consumed and produced bytes, and clears transient buffer pointers after each call. |

Counts include every physical source line in the linked adapter files, including comments and blank lines. They exclude the common runtime, client code, build rules and benchmark harness. The zlib log-report application reuses the same zlib adapter. The JSON quote application uses a separate [58-line plugin](../applications/json_quote/plugin.c) that also checks the two-field request schema and handles batches. The earthquake report uses its own [76-line plugin](../applications/event_report/plugin.c) to extract two fields from nested GeoJSON and return a timestamp and significance value per record. Its [caller](../applications/event_report/report.c) supplies the buffers and computes the hourly peaks. These counts describe the evaluated entry points. Porting a different public API can require additional code, especially when it returns pointers or calls back into the client.

The four operation adapters passed a clean host rebuild and functional run with `make -C software -f Makefile.runtime check-libraries`. The [operation measurements](../results/library-fpga-summary.csv) and the [two complete application comparisons](../results/library-boundary-cost/README.md) record the scope of the FPGA evidence.
