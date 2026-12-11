# Batching independent JSON requests

A 2,048-record worker executes the same known sequence in groups of 16 or 64. Both fit the one-page mailbox. The underlying parser, payload bytes, quotes and validation are the same. Grouping 64 records uses 32 processing calls per worker, compared with 128 calls for groups of 16. The dependent client remains limited to one record per call.

## FPGA comparison at equal batch sizes

Across six rotated r3 FPGA guest boots, all 73,728 quotes passed. Every guest used one build with capacity for 64 records per call. The order of the six route/batch combinations changed between boots. All three routes used the same parser, caller and deterministic in-memory sequence. The isolated paths used the same one-page mailbox.

| Records per call | Processing only, IPC / protected | Complete worker lifetime, IPC / protected |
| ---: | ---: | ---: |
| 16 | 1.043× [1.039–1.050] | 1.013× [1.008–1.020] |
| 64 | 1.014× [1.011–1.018] | 0.996× [0.993–0.997] |

Entries are medians of paired within-boot ratios, with the full observed range. At 64 records per call, protected RPC saved cycles in processing on every boot, but ordinary IPC finished the complete worker lifetime first on all six. Moving from batches of 16 to 64 sped up ordinary IPC by 1.055× and protected RPC by 1.037× over the full lifetime. These results describe an offline caller with all inputs available. The [dependent worker](../worker-lifetimes) needs the preceding quote to select its next input and cannot make the same trade.

[Summary](summary.txt) · [Image manifest](images.json) · [Board sessions](session.txt). Configure the r3 public-API carrier with `--offline-batches --streams 32 --public-api-r3` and use the standard JSON packager. This performance guest selects the six normal application tests. To reproduce the ratios, decompress the six offline64-order*.log.gz transcripts and pass them in order to `software/applications/json_quote/summarize_fpga.py --offline-batches --streams 32`.

## Linux host control

A single x86-64 build with GCC 9.4.0 and `-O2 -DQUOTE_BATCH=64 -DQUOTE_STREAMS=32` ran direct and separate-process calls at batch sizes 1, 16 and 64. Each of the six combinations appeared twice in each execution position across 12 rotations. All 147,456 quotes passed the independent oracle. The primary measure includes worker creation, all processing and teardown.

Across paired rotations, the separate Linux socket worker's median lifetime speedup from grouping 64 records instead of 16 was **3.97×** (3.28–4.81×). The direct-worker median was 2.72×. Absolute host timings depend on scheduling and load. These are native comparisons of batch sizes. The paired FPGA comparison above uses seL4 IPC.

Build with `make -C software -f Makefile.runtime BUILD=OUT CFLAGS='-O2 -g -DQUOTE_BATCH=64 -DQUOTE_STREAMS=32' json-quote` using an absolute build path. Run `python3 software/applications/json_quote/bench.py OUT FRESH_RESULTS --streams 32 --batch-size 64 --include-batch16`. [Native trials](native.csv) · [Individual intervals](native-intervals.csv.gz)
