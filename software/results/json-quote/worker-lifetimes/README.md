# JSON worker lifetimes

One worker processes 2 or 32 copies of the original 64-record request stream between initialization and teardown. Each copy starts with the same first request, verifies each quote against its fixture and checks the final digest. Batch size one uses the previous answer to choose the next input. Batch size 16 uses the known input stream. Both return the same sequence of quotes.

The native CSVs cover eight rotations each of direct calls and separate-process IPC at both batch sizes. Native timings use the host clock. The FPGA experiment measures core-wide cycles on r3. Its primary outcome is total cycles from the start of worker setup to the end of teardown, divided by verified records. Each rotation pairs IPC and hardware at the same batch size.

Configure a fresh checked r3 carrier with `testing/configure_json_quote_os.py --public-api-r3 --streams 2` or `--streams 32`, supplying its checkout, build and carrier directories. Package the guest with `testing/package_log_report_os.py --json-quote`. Pass each lifetime's six ordered FPGA logs to `software/applications/json_quote/summarize_fpga.py --r3-controls --streams N`.

## FPGA results

Median paired speedups over ordinary seL4 IPC cover worker setup, initialization, processing, finalization and teardown. Brackets give the observed range across six rotated guest boots per lifetime, all using the same r3 FPGA. All 12 boots passed the route, output, recovery and completion checks.

| Records per worker | One record per call | 16 records per call |
|---:|---:|---:|
| 128 | 1.011× [1.010, 1.012] | 0.977× [0.976, 0.981] |
| 2,048 | 1.187× [1.178, 1.194] | 1.010× [1.007, 1.014] |

The sequential client releases its next small JSON input after using the previous reply. The offline client can send 16 records together. Reusing a worker for 2,048 sequential requests saved 15.7% of complete lifetime cycles. The 16-record offline batch saved about 1.0%. Input and output stay in memory, each stream repeats the same fixtures, and the measurement excludes OS boot and external I/O. The 128- and 2,048-record cases use separate guest builds. Each pairs hardware and IPC within its own image.

The archived summaries report steady processing and whole-lifetime cycles separately. Decompress the twelve life-*.log.gz files before running the checker. The two image manifests retain the source, linked images and NBF hashes. session.txt records the bitstream and board verdicts.

## Can a short worker predict which transport wins?

The [original 64-record experiment](../public-api-r3/README.md) projected the worker lifetime needed to recover the extra cost of protected RPC. We checked this projection against the independently built 128- and 2,048-record guests. For each rotation and batch size, take the measured IPC minus protected cycles at 64 records and add the 64-record processing saving once for each additional block of 64 records. This charges setup and teardown once. Positive values favor protected RPC.

| Records | Records per call | Predicted lifetime cycles saved | Measured lifetime cycles saved |
| ---: | ---: | ---: | ---: |
| 128 | 1 | 51,038 | 55,982 |
| 128 | 16 | −99,343 | −106,885 |
| 2,048 | 1 | 2,659,096 | 3,269,873 |
| 2,048 | 16 | 149,381 | 104,681 |

Medians across six rotations are rounded to the nearest cycle. The short run predicted the winning route in all 24 longer comparisons. At 2,048 records it underestimated the saving for sequential requests by 19% and overestimated the saving for batched requests by 43%, relative to the measured median. The same repeated input stream and board were used throughout. This checks extrapolation across worker lifetimes for one workload.

Across the two batch sizes and three lifetimes, median extra protected-worker setup cost ranged from 72,000 to 82,000 cycles and extra cleanup from 49,000 to 52,000 cycles (rounded). Both contribute to the fixed cost of isolation relative to ordinary IPC. Individual phase medians need not sum to the median lifetime difference. Reproduce the [paired cycle counts](projection.csv) with [check_projection.py](check_projection.py), which revalidates all 18 archived guest transcripts.
