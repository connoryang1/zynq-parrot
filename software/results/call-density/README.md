This experiment measures how often a complete zlib log-report application crosses a library boundary for different streaming buffer sizes. It pairs native Linux process and direct execution and separately reanalyzes the accepted PYNQ-Z2 trials where hardware RPC, IPC and direct execution ran on the same processor.

## Native experiment

The application processes the pinned NASA HTTP fixtures and compares each full report with the independent expected text. A persistent client/worker handles eight identical reports. Each trial runs six path/profile combinations in a balanced order, starting a new program for each combination. Both paths use the same input/output buffer limits within each pair. Fine, narrow and wide use 256/512, 1024/2048 and 8192/32768 bytes respectively. Each condition processes fixtures in ascending size. Time includes opening, initializing and closing the worker or direct plugin instance as timed by the existing native harness. Host program startup and the harness's initial dlopen lie outside that interval.

The Linux x86-64 build used GCC 9.4.0, -O2 and the existing Unix SOCK_SEQPACKET worker. Timing uses CLOCK_MONOTONIC_RAW on a shared host during other research activity. Ratios are medians across six paired trials. The ranges describe those trials. Native transport, buffer copying, scheduling, library work and reporting all contribute to the measured time. For reproduction from the worktree root, choose a fresh build directory and result filename.

```sh
build=$(mktemp -d)
make -C software -f Makefile.application BUILD="$build" check-application-reuse
python3 software/applications/log_report/bench_call_density.py "$build" /tmp/rpc-density-new.csv
python3 software/applications/log_report/summarize_call_density.py
```

The summary script reads the checked-in native CSV and retained board CSV. The new raw file from a reproduction can be compared with native.csv. All native calls in the table are per verified report. The hardware branch's one-page transport and older physical results have their own scope.

All 864 reports passed. For the 1 MiB fixture, median lifecycle-inclusive milliseconds per report were as follows. Times are separate medians across trials. The final column uses the median of the within-trial ratios.

| Profile | Calls/report | Direct ms | Process ms | Paired process/direct |
| --- | ---: | ---: | ---: | ---: |
| Fine | 2050 | 5.89 | 1381.38 | 205.52× |
| Narrow | 513 | 5.28 | 366.12 | 67.14× |
| Wide | 33 | 5.06 | 24.76 | 4.93× |

The wide host worker beats the narrow host worker substantially on aggregatable input. Native magnitudes are specific to this process harness and host. The accepted FPGA experiment has its own IPC implementation and favored narrow IPC.

## Physical comparison

For each accepted eight-request board trial, select the faster measured IPC profile for that input, keeping direct and hardware from the same trial. Compute the hardware premium as (hardware − direct) / direct and the fraction recovered as (IPC − hardware) / (IPC − direct), using the complete lifetime for each path. Report the median of four individual ratios and retain negative values. Selecting the fastest IPC independently each trial is a conservative comparator. The first-caller lifecycle order effect especially affects 64 KiB. The board data come from the pre-existing persistent experiment, with a distinct software transport from the native experiment.

| Input | Hardware premium over direct | Median fraction of IPC premium recovered | Range across four rotations |
| --- | ---: | ---: | ---: |
| 64 KiB | 21.99% | −8.91% | −76.56 to 12.90% |
| 256 KiB | 18.67% | 20.03% | 19.75 to 20.43% |
| 1 MiB | 17.25% | 23.91% | 23.85 to 24.14% |

## Interpretation for the paper

A request-at-a-time JSON workload would test a different restriction on batching. Give a caller one length-delimited record at a time, use the existing jsmn adapter to parse it, and have the caller consume a checked scalar result before the next request. Include an offline batch control for the case in which all inputs are available. Measure input-to-answer time, throughput, calls and bytes copied. Keep the vendor library, authority, permitted outputs and oracle the same for direct, process and hardware paths. Report adapter size and library changes so readers can judge the engineering cost of isolating another library.

A feature comparison should name who can map private memory, grant entry, revoke a binding and recover after a failure, plus what validation remains the caller's job. The normal-operation library image uses descriptor v1. Fault and budget results on another seL4 image have a separate scope. List trusted loader/kernel/runtime components and distinguish architectural permissions from timing channels. Direct execution is the reference for performance only.
