# Batching independent JSON requests

A 2,048-record worker executes the same known sequence in groups of 16 or 64. Both fit the one-page mailbox. The underlying parser, payload bytes, quotes and validation are the same. Grouping 64 records uses 32 processing calls per worker, compared with 128 calls for groups of 16. The dependent client remains limited to one record per call.

## Linux host control

A single x86-64 build with GCC 9.4.0 and `-O2 -DQUOTE_BATCH=64 -DQUOTE_STREAMS=32` ran direct and separate-process calls at batch sizes 1, 16 and 64. Each of the six combinations appeared twice in each execution position across 12 rotations. All 147,456 quotes passed the independent oracle. The primary measure includes worker creation, all processing and teardown.

Across paired rotations, the separate Linux socket worker's median lifetime speedup from grouping 64 records instead of 16 was **3.97×** (3.28–4.81×). The direct-worker median was 2.72×. Absolute host timings depend on scheduling and load. These are native comparisons of batch sizes. FPGA speedups over seL4 IPC require paired hardware measurements.

Build with `make -C software -f Makefile.runtime BUILD=OUT CFLAGS='-O2 -g -DQUOTE_BATCH=64 -DQUOTE_STREAMS=32' json-quote` using an absolute build path. Run `python3 software/applications/json_quote/bench.py OUT FRESH_RESULTS --streams 32 --batch-size 64 --include-batch16`. [Native trials](native.csv) · [Individual intervals](native-intervals.csv.gz)
