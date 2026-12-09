This experiment measures a caller obtaining an integer quote from a request that passes through an isolated JSON parser. A caller waiting for one reply and an offline caller with the whole request sequence available exercise different batching opportunities. The process and direct controls use identical input, parser source and caller-side checks.

## Workload

Each of 64 in-memory requests is a compact JSON array containing SKU and quantity. A private service adapter invokes the unchanged vendored jsmn parser and returns the two parsed integers. The caller checks the returned count, output length, SKU, and quantity before indexing a private price table, calculates integer cents and formats a JSON reply. The next online request depends on the checked price. Four groups of 16 pre-recorded identical inputs supply the offline control. Both paths consume and verify all replies. The digest, input lengths and response totals have an independent Python oracle. This small, deterministic quote service exercises a specific schema and request dependency. It omits external client/network time, persistence and production traffic.

The existing generic JSON plugin returns token counts and root type. This benchmark adds a schema-specific adapter for the same bundled parser to return values usable by the caller. Each batch has one cross-boundary invocation. A request batch never exceeds one page even including its envelope. Per lifetime the caller supplies 384 JSON bytes and obtains 512 logical result bytes, in addition to framing, padding, lifecycle operations and transport metadata. These are logical payload bytes; byte counts do not measure all internal traffic. Direct mode calls the same adapter using local buffers. The online interval starts with the selected request available and ends after the caller has checked and formatted its reply. Offline intervals cover blocks of 16, so their elapsed time per record is a throughput metric. Each first request or block remains in the measurement.

## Native evidence

The Linux x86-64 native socket worker uses a separate process under the caller's UID. Direct and process each run online and batched, with all four conditions in balanced order across eight fresh worker lifetimes per condition. Build and timing use GCC and CLOCK_MONOTONIC_RAW in the native runner. Sources and results were collected on a shared host during unrelated compute activity. All 2,048 end-to-end replies passed. [Trial rows](native.csv) and [individual brackets](intervals.csv) preserve the complete observations.

| Path | Online median request | Online p95 request | Online throughput | Offline throughput, groups of 16 |
| --- | ---: | ---: | ---: | ---: |
| Direct | 14.95 µs | 63.00 µs | 19,010 quotes/s | 170,027 quotes/s |
| Linux socket process | 523.53 µs | 1,810.01 µs | 1,321 quotes/s | 23,657 quotes/s |

Per-condition values are the median across eight trial statistics. Each trial uses 64 individual request intervals or four block intervals, and calculates throughput from the full request loop. Initialization and cleanup are recorded separately and charged in lifetime_ns. Host process throughput gained approximately 17.9× when all inputs were available beforehand. These figures characterize this native harness. A fast-path hardware comparison requires the FPGA runs with the same application.

A second build allows all 64 pre-recorded requests and replies to fit into one 4 KiB mailbox. With a fresh eight-trial schedule on the shared host, process throughput medians were 754 online and 177,775 offline quotes/s. The median paired offline/online throughput ratio was 206.7×. The direct medians were 8,327 and 454,920 quotes/s. Groups of 16 and 64 were evaluated in separate host runs with different online baselines. Only within-run ratios are interpretable. The target currently measures groups of 16; its offline comparison has room for further IPC amortization. [Full-stream trials](full-batch/native.csv) and [intervals](full-batch/intervals.csv).

Reproduce from the worktree root with fresh output paths.

```sh
build=$(mktemp -d)
make -C software -f Makefile.runtime BUILD="$build" json-quote
python3 software/applications/json_quote/bench.py "$build" /tmp/json-quote-new
full=$(mktemp -d)
make -C software -f Makefile.runtime BUILD="$full" CFLAGS='-O2 -g -DQUOTE_BATCH=64' json-quote
python3 software/applications/json_quote/bench.py "$full" /tmp/json-quote-full --batch-size 64
```

## BlackParrot and QEMU

The OS carrier invokes the same quote loop and parser in direct mode, ordinary seL4 IPC, and on BlackParrot with an explicitly hardware-routed binding. Each service path creates a fresh worker, reuses it for the sequence, and destroys it. Protected and ordinary IPC use the same one-page shared buffer and data layout. Each test verifies all 64 complete quotes, the exact digest and payload counts. Transport counters must record the selected route for INIT, each invoke, and CLOSE. Output publication follows timing and includes every call interval. body includes service setup, processing and cleanup but excludes the outer test harness creating the caller process, OS boot and input arrival.

The patched OS baseline and hardware image belong to the descriptor-v1 library configuration. The carrier creates a private CSpace and VSpace. In the pinned seL4_libs checkout, sel4utils also copies the worker's own VSpace/TCB, CNode, ASID pool and designated fault endpoint into that CSpace. The harness grants a service endpoint, startup-control endpoint and the shared mailbox. Timing results characterize bounded successful operations under those authorities. The ordinary Linux worker similarly retains ordinary UID authority. Revocation, budget enforcement and recovery on a newer hardware revision require qualification on that exact revision.

For reproduction, materialize separate source and build directories for each platform. Configure with testing/configure_json_quote_os.py and build with Ninja. For the BlackParrot target, testing/package_log_report_os.py --json-quote emits six images rotating all mode/profile combinations. The same firmware code and data are used with a single initialized trial-index record changed. Use the coordinated serialized board workflow and check each transcript with software/applications/json_quote/check_target.py. For QEMU, use the accepted RISC-V QEMU binary and run the guest to the seL4 suite success marker. QEMU times serve as functional diagnostics only.

## Qualifying the checked-word r3 image

The second carrier pins software checkpoint `a73d513b64179fe1582b1c084e6beb14bf479e83` and targets the ASID-tag r3 RTL `e232bc1cf5` packaged by top `20403e75d`. Retargeting, local fences, ASID reuse and a 255-unit budget are enabled. Successful hardware calls use the checked public word entry point once and require a completed disposition, successful status and the expected reply length. Both transport paths still resolve and validate the shared-page envelope. The worker gets a receive-only service endpoint, its own startup/fault endpoint and the shared mailbox. The parent removes the worker's CNode, VSpace, self-TCB and ASID-pool capabilities before first dispatch. This limits the worker's explicit authority. The guest's debug console and same-core timing channels fall outside this measurement.

Six normal cases occupy balanced positions exactly as in the descriptor-v1 image. Two additional hardware cases request a benign synchronous service exception and a finite compute operation exceeding the 65,280-cycle budget. Each checks denial of an invalid binding, a server-fault result, refusal of a retry on the revoked binding and clean recovery with a new binding and a full verified quote sequence. The private qualification kernel prints the scalar cause after authenticating the privileged fault record. The checker requires causes 2 and 10 respectively. Ordinary seL4 IPC and QEMU cannot exercise the protected hardware transition. A staged firmware image alone supplies build evidence only.

Use fresh carrier, checkout, build, package and output directories. Request `--rpc-r3-checked` from `testing/materialize_log_report_carrier.py`, configure with `testing/configure_json_quote_os.py` and build with Ninja. Package the BlackParrot ELF with `testing/package_log_report_os.py --json-quote`; use the canonical BlackParrot `nbf.py` with `--nbf-tool` if the packaging worktree has no nested RTL checkout. Run `software/applications/json_quote/check_target.py --platform fpga --r3-controls --trial N BOARD_LOG` on each complete board transcript. Give all six ordered transcripts and `--r3-controls` to `summarize_fpga.py` for paired per-record loop and inclusive lifecycle comparisons.

The baseline and restricted r3 private QEMU guests each passed the entire six-test suite. Each transcript contains 256 independently checked quote replies across four profiles and 136 complete timing brackets. The r3 transcript checker also rejected copies with a missing bracket and an incorrect IPC route count. [Baseline QEMU transcript](qemu.log) and [restricted r3 QEMU transcript](qemu-r3.log).

The checked-r3 packager verified the checked call symbol, RISC-V server return instruction, kernel configuration and authenticated-fault diagnostic in the linked images. Six NBF payloads were produced and verified byte-for-byte against their SHA-256 records. Each rotation differs from trial zero in one initialized ordering record. The first FPGA rotation verified the digest and byte counts on both direct and ordinary seL4 IPC paths at batch sizes 1 and 16. The hardware adapter reported failure during INIT and completed zero quote requests. The harness printed authenticated causes for the two explicit fault controls. The checked backend reported fallback-safe UNSUPPORTED at INIT. A full-width length control on the same bitstream passed INIT at both batch sizes. The first parser request then completed with INVALID_ARGUMENT and an empty reply. Neither trial provides protected application timings. [Backend disposition](rejected-r3-disposition.txt) and [full-width control](rejected-r3-fullwidth.txt). [First rotation results](rejected-r3-trial0.txt). [Checked r3 image manifest](r3-fpga-images.json) and [historical descriptor-v1 manifest](fpga-images.json).

The first r3 configuration attempt stopped at a source assertion for the older library carrier’s pool size. The pinned r3 driver exposes its own large-pool build option. The configurator now patches the original pool literal only on v1 and sets the r3 option on the newer driver. Both final r3 builds started from freshly materialized sources.

## Public protected-RPC API on r3

Six independent FPGA boots completed every order rotation and recovery check using the public copied-message API and the service's native C TLS. With the worker initialized, the paired median IPC/hardware ratio was 1.208× for individual requests and 1.043× at batch 16. Including worker creation and teardown for 64 requests yielded ratios of 0.992× and 0.976×. The specialized word API remains under investigation. [Raw evidence and exact source changes](public-api-r3/README.md)
