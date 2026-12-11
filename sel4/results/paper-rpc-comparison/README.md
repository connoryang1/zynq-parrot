# Application speedup under batching

![RPC speedups for JSON and B+tree](rpc-comparison.png)

Each point is the median ratio of ordinary IPC cycles to protected RPC cycles, paired within each FPGA guest boot. Whiskers span the observed minimum and maximum. The dashed line marks equal time. The panels use different vertical scales.

**a. JSON.** Each worker parses a stream of small records. The dependent client checks each answer before choosing the next input. The offline client knows the inputs ahead of time and batches 16 per call. Both paths include worker creation, setup, processing and teardown. Each point covers six guest boots with rotated backend order. The 64-record result uses the earlier guest, and each longer lifetime uses its own build. At 2,048 records the sequential worker saves 15.7% of lifetime cycles, while offline batching leaves a 1.0% saving.

**b. B+tree.** The checked hardware client always makes one call per key. Software sends one key, the whole request, or up to four keys per IPC. The four-key limit keeps each message within the RISC-V seL4 message registers and gives the fastest measured software baseline, with a median checked-RPC speedup of 1.095×. Within each of three boots all paths process the same 288 measured lookups and match the same checksum. Timings include request parsing and response formatting after warmup. Binding and worker setup occur outside this interval. The same measured checked-client total is the denominator for all three comparisons on each boot. The two batched software paths each use the mean of two passes in counterbalanced order. The scalar software and checked hardware paths each ran in a fixed position.

[Vector figure](rpc-comparison.pdf) · [Paired cycles](paired-cycles.csv). Run `python3 render.py` with Matplotlib 3.7 and the two pinned Git revisions available locally to regenerate the panel and data. The JSON point estimates come from the public library API. The B+tree measurements use the checked word API.
