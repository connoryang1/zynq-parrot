# The same catalog parser in a Linux helper process

Linux runs the client, a persistent Unix-domain socket worker and a persistent shared-memory worker as separate processes. Both workers read the same 64 USGS records from their own read-only mappings. The socket carries a four-byte record index and a four-byte reply using `AF_UNIX/SOCK_SEQPACKET`. The shared mailbox carries the same two integers, with a process-shared futex for request and reply notification. The client also runs the parser locally. All three paths check every returned significance against the same independent Python oracle. The indexed interface assumes both sides have the catalog in advance.

Each invocation warms all three paths, then measures six reports per path. Each report covers all 64 records in file order. The six permutations place each path first, second and third twice. The timing window includes the loop, request, parse and reply check. It excludes process creation, warmup, terminal output and teardown. Measurements describe normal execution with a cooperative worker and process address-space isolation. The test does not sandbox system calls or exercise a Linux userspace protected-call binding.

The RISC-V build verifies and links the [original FPGA parser](../parse.c) at its original entry address. The executable's parser section has SHA-256 `488737efecf73634cbb0b06226fca6d5932aa7c6fe217047081563dc005df91b`. Linux reads the same BlackParrot physical cycle counter as the [bare-metal catalog benchmark](../README.md). The host build compiles the parser for the host ISA and measures elapsed nanoseconds.

## Linux 6.6 on the corrected FPGA

| Path | Median cycles per checked record | Range of boot medians |
|---|---:|---:|
| In-process parser | 26,964 | 26,689–26,999 |
| Unix-domain socket helper | 129,835 | 128,444–130,980 |
| Shared-memory helper with futex notification | 109,052 | 108,613–109,293 |

Stock Linux 6.6 booted on one BlackParrot core. Three complete boots each ran six timed passes per path. Subtracting the local timing within each trial gave median extra costs of 102,836 cycles for sockets and 81,636 for futex IPC. The helper was already running and received one record index per round trip. These costs include Linux wakeup, scheduling and synchronization plus any change in cache behavior. One additional boot timed out before the shell appeared. The board recovered, and the identical image completed on retry. [Boot records and hashes](sessions.json) · [Measured tables](fpga.csv) · [Startup timeout transcript](startup-timeout.log.gz)

The [bare-metal comparison on this bitstream](../../../../asidtag-r3-area/frontend-correction/README.md#matched-fpga-replay) measured 20,840 cycles locally and 20,850 through hardware for the same parser instructions and records. Even the local paths differ across environments. A Linux deployment speedup requires running the isolated library through a Linux-authorized hardware binding; that path has not been measured. The [Linux integration design](../../../../../../PROTECTED_RPC_LINUX_DESIGN.md) describes the missing userspace binding.

## Build and reproduce

Run `build.sh OUTPUT host` and execute `taskset -c CPU OUTPUT/catalog` on an available CPU. For the FPGA, use `build.sh OUTPUT blackparrot` with `ZP_INSTALL_DIR` pointing at the bare-metal toolchain and `LINUX_CROSS` set to the Linux cross-tool prefix including its trailing hyphen. The build reads the corpus and jsmn header from Git revision `1d6b97104af175bb1e58ac50b7488c0e48235ec5`. For either build, run `python3 summarize.py TRANSCRIPT` to obtain median cost per checked record. The six passes share a boot and a pair of workers per invocation.

## Native Linux controls

On bp1 (x86-64 Linux 5.15.0-139-generic, GCC 9.4.0, pinned to logical CPU 0), the median per record was 2.94 µs locally, 16.09 µs over the socket, and 8.37 µs through the futex mailbox. These are host elapsed times. [Checked transcript](host.txt)

A separate [existing full-report benchmark](https://github.com/connoryang1/zynq-parrot/tree/77ad7562d88d2f74e44c6ebae8405c3ef3359b63/software/applications/event_report) sends the record bytes to a Linux plugin worker, receives both timestamp and significance, and produces the hourly report. We repeated its 12 rotations pinned to CPU 0. The median socket processing time for a 64-record report was 4.31 ms at one record per call and 2.50 ms at two records per call. This gives an application example with payload transfer and feasible batching. [New measurements](host-event-report.csv) · [Previously retained measurements](https://github.com/connoryang1/zynq-parrot/blob/77ad7562d88d2f74e44c6ebae8405c3ef3359b63/software/results/event-report/native.csv)
