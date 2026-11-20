These unmodified source snapshots make the ordinary-library experiments reproducible without a network connection. Each file's upstream commit URL and SHA-256 is recorded in [manifest.json](manifest.json), and the upstream licenses are retained beside the sources.

| Library | Version or commit | Experiment |
| --- | --- | --- |
| [jsmn](https://github.com/zserge/jsmn) | v1.1.0, `fdcef3ebf886fa210d14956d3c068a653e76a24e` | Length-bounded JSON parsing; private reusable token storage |
| [LZ4](https://github.com/lz4/lz4) | v1.10.0, `ebb370ca83af193212df4dcbadcc5d87bc0de2f0` | Safe block decoding; produced output length |
| [BLAKE2 reference](https://github.com/BLAKE2/BLAKE2) | `ed1974ea83433eba7b2d95c5dcd9ac33cb847913` | Unkeyed one-shot and incremental BLAKE2s |
| [zlib](https://github.com/madler/zlib) | v1.3.1, `51b7f2abdade71cd9bb0e7a373ef2610ec6f9daf` | Streaming zlib decode with private allocator callbacks |

The adapters live in `software/examples/libraries/`. They do not modify upstream library code. The zlib build selects upstream `Z_SOLO` and `NO_GZIP` options because the service accepts zlib streams and supplies its own allocator. The LZ4 build selects the upstream freestanding interface with standard memory functions. No dictionary, compression level, algorithm, or input-specific fast path is tuned inside the runtime.

Fixture generation runs outside the timed operations. `testing/make_library_fixtures.py` uses Python JSON and hashlib oracles, exact original decode bytes, and upstream LZ4 compression to generate deterministic inputs; source/data hashes are retained with results. Local allocator and library callbacks remain inside the isolated domain and do not require a cross-domain callback mechanism.
