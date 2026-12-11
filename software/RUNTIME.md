This runtime calls ordinary stateful C libraries in a separate protection domain while preserving synchronous application control flow. It supplies lifecycle, copied arguments, bounded allocation, explicit completion outcomes and a common client API above the existing one-pair call gate. Linux uses an exec-created worker; BlackParrot uses the existing descriptor and instructions without seL4 or RTL changes.

## API and build

A library adapter exports `const prpc_plugin prpc_plugin_v1` with `init`, `invoke` and optional `fini` hooks. Internal pointers, parser tokens, stream objects and allocator callbacks remain service-private. Only arguments crossing the application boundary need flat buffers or scalar handles; pointer graphs shared with the application require serialization.

```c
prpc_client library = prpc_process_client(process); /* or prpc_blackparrot_client(binding) */
prpc_buffer buffers[] = {prpc_input(encoded, encoded_bytes), prpc_output(decoded, capacity)};
prpc_result result;
int transport = prpc_invoke(&library, 1, NULL, buffers, 2, &result);
/* Check transport, result.service_status and the library's result word.
   On success, result.sizes[1] gives the published output prefix. */
```

Backend construction/lifecycle remains explicit: native uses `prpc_process_open`/`close`; a BlackParrot embedding constructs the address spaces/binding and exchanges INIT/CLOSE envelopes. Small typed wrappers can preserve familiar application function signatures. `examples/text_client.c` is a complete executable, and `examples/libraries/` wraps unmodified jsmn, LZ4, BLAKE2s and zlib in 35/20/30/52 physical source lines respectively, including includes and registration. Their pinned versions, licenses and source hashes are in `vendor/`.

```sh
make -C software -f Makefile.runtime test check-libraries
/tmp/prpc-build/text-client /tmp/prpc-build/prpc-worker /tmp/prpc-build/text-plugin.so 'Hello library'
make -C software -f Makefile.runtime check-rv64 RISCV_CC=/path/to/riscv64-unknown-elf-gcc
```

The client prints `HELLO LIBRARY`. Supply absolute worker/plugin paths. The native backend requires Linux `/proc/self/fd`, Unix `SOCK_SEQPACKET`, `posix_spawn` and `dlopen` (tested with GCC 9.4/glibc 2.31); target compilation uses GCC 15.2/newlib.

The LZ4 example offers two compatible call forms. Existing callers use method 1 with input then output. Callers can use method 2 with output then input and read the output length from sizes[0]. The latter avoids moving the decoded block within the reply packet. It saved 3.41–4.89% of complete protected-call cycles for the two 3 KiB inputs. [FPGA comparison](results/alignment/runtime-premium/lz4-layout/README.md)

The zlib adapter also accepts method 2 with output then input. Method 0 resets the stream and method 1 accepts input then output. Both inflate methods report consumed and produced bytes in words[1] and words[2], and the output size follows its buffer position. With one reset and two input chunks per transaction, output-first saved 1.26–2.55% across six FPGA cases. [Streaming zlib results](results/alignment/runtime-premium/zlib-layout/README.md)

## Supported semantics

| Capability | Contract |
| --- | --- |
| Initialization | Exactly one successful init per instance; calls before init are rejected. Init receives a copied configuration blob. Failed init is terminal, with the plugin status returned separately. Native startup includes fresh exec and dynamic-loader initialization. |
| Persistent state | Opaque state remains private and survives successful calls and application errors. Healthy close runs fini once. Reopening constructs a new state; requests are never transparently replayed. |
| Arguments | Four 64-bit words, up to four IN/OUT/INOUT buffers, 8,192 default total payload bytes including alignment padding. Nonempty default plugin views are eight-byte aligned; copy into an aligned arena object if greater alignment is required. A single 8,192-byte buffer still fits. No caller pointer/function pointer crosses the envelope. |
| Output | A plugin may shorten OUT/INOUT views within their capacity. All reply spans are checked before publishing any private caller output. Prefix lengths appear in result.sizes; caller tails remain unchanged. Invoke replies omit IN-only payload. An application error publishes no buffers but can return result words and change private state. |
| Allocation | Zero-filled, aligned bounded bump arenas; native and real-library target instances supply 64 KiB each of persistent and scratch storage. Scratch is erased/reset after dispatch; persistent is erased on graceful close. No individual free/realloc: reuse objects or recreate the instance. Native libc malloc remains available and is not covered by the arena quota. |
| Callbacks | Native brokers at most eight synchronous scalar callback requests per operation, including init/fini; the host authorizes numeric operations. Same-handle reentry/close returns BUSY. Host callbacks must return promptly. BlackParrot callbacks return UNSUPPORTED. Ordinary library allocator callbacks, such as zlib's zalloc/zfree, remain local and work on both backends. |
| Failure | No retry or fallback after uncertain execution. Crash, timeout, malformed completion or committed hardware failure quarantines the binding; later calls return REVOKED. External/callback effects are not rolled back; fini is skipped on poisoned instances. |

`PRPC_DATA_SIZE` sets the compile-time payload limit; build caller and worker with the same value and size backend mappings for the actual envelopes. The application comparison uses 65,536 bytes to permit a wide IPC profile; its accepted OS hardware binding still has a one-page mailbox.

`prpc_invoke` returns transport status independently of `result.service_status` and library-specific result words. NOT_STARTED is precise only for failed native launch or the architectural BlackParrot outcome. Native failure after queuing work, TIMEOUT, COMMITTED_FAILED or PROTOCOL means execution may have happened. Reopen/rebind and explicit application recovery are required. A caller-owned monotonic sequence detects stale envelopes; it does not prove service-result freshness or correctness.

Use one owning thread per instance and serialize open/call/close. BUSY detects callback reentry, not multithreaded exclusion. Caller buffers must live through the entire operation, including callbacks; plugin views expire on return. Overlapping caller buffers, result/buffer aliases, overflow, invalid flags, oversized messages and invalid reply shapes are rejected. Mailbox aliases are shared protocol storage: the staged fallback preserves marshalling, but private-buffer immutability/publication guarantees do not extend to storage deliberately shared with the peer.

Native isolation is separate-process memory/fault containment under the same UID. Exec avoids inheriting application memory; the worker closes unrelated descriptors before plugin constructors, uses an empty environment, disables core dumps and has its own process group. Filesystem/network/syscall/signal access remains governed by ordinary OS policy. The application must retain compatible SIGCHLD disposition and worker ownership: do not reap its PID elsewhere or use SIG_IGN/SA_NOCLDWAIT while an instance exists. Open rejects an already incompatible disposition; close reaps the owned child.

The native exchange deadline covers socket and callback exchanges, but does not preempt host callback code or bound posix_spawn/kernel cleanup. Timeout signals the worker process group; close performs reaping. BlackParrot supports one caller/server pair, one in-flight call, bounded nonblocking handlers and no nesting/callbacks. Arbitrary blocking, preemption, cancellation and unbounded execution remain open.

## BlackParrot embedding and software protocol

The privileged embedding owns executable loading, distinct Sv39 roots, page authorization/prefaulting, SP/GP/TLS construction, descriptor installation, generation tokens, fault records, revocation and scrub. This repository supplies a bare-metal measurement loader, not a production OS driver or general loader. The fixed entry preserves TP for an embedding that supplies real TLS; the tested libc subset does not establish general TLS/C++/global-state compatibility. `bp_protected_rpc.h`, the shared hardware ABI and RTL remain unchanged.

Map the 8,312-byte mailbox only into the paired domains at their local virtual addresses (three 4 KiB pages). Keep server context, arenas and request snapshot private. Four gate arguments carry mailbox offset, request capacity, software wire ABI 3 and zero. The unchanged hardware descriptor carries four request words and one acknowledgement; the acknowledgement is the exact reply-envelope length, checked against a private header snapshot. Plugin registration remains ABI 1. Rebuild callers/workers/server images together when changing software wire ABI; wire ABI 3 is incompatible with the earlier ABI-2 envelope/entry.

The default path packs into the mailbox, copies the request privately at the server, and validates/publishes the reply while the paired peer is inactive. `PRPC_BP_STAGED` retains extra caller staging copies. `PRPC_BP_PACKED` is a diagnostic layout control that opts out of the default eight-byte view alignment. Every transmitted alignment byte is zeroed and counted in the payload limit. Staged fallback also handles unaligned mailboxes and mailbox aliases. These are copied-message semantics under exclusive paired ownership, not concurrent access to application data.

The adapter can sit above existing descriptor-v2 synchronous-fault recovery. The final physical library evaluation deliberately uses an older accepted descriptor-v1 normal-operation route; it does not qualify newer fault-recovery behavior physically.

## Complete-operation FPGA results

The final same-image comparison passes 21 operations through six paths, three program trials and 64 warm samples per combination: 24,192 complete warm operations, plus separate first-operation and init records. Every operation checks exact bytes/digests/token counts and unchanged output tails. The host verifier recomputes min/median/nearest-rank p95/max from unsorted raw samples. The accepted source is `fada2360` on `experiment/protected-library-runtime-alignment`.

The generic improvements are direct-mailbox marshalling, compact output prefixes and aligned buffer views. The SDK RV64 memcpy uses byte copies when source/destination alignments differ; aligning intermediate views avoids that cost without editing or tuning the libraries. Results below are cycles, reported as the median of three per-trial medians. Direct runtime uses aligned views; the two mailbox columns select only the layout within the same executable.

| Complete operation | Same handler | Direct runtime | Packed mailbox | Aligned mailbox | Alignment reduction |
| --- | ---: | ---: | ---: | ---: | ---: |
| JSON, 64 input bytes | 2,030 | 3,029 | 3,700 | 3,709 | -0.24% |
| JSON, 3,072 input bytes | 72,295 | 74,263 | 75,873 | 75,868 | 0.01% |
| LZ4 binary, 3,072 output bytes | 16,010 | 21,219 | 39,576 | 25,294 | 36.1% |
| LZ4 log, 3,072 output bytes | 23,555 | 27,844 | 45,145 | 30,661 | 32.1% |
| Incremental digest, 3,072 bytes, four calls | 110,905 | 115,273 | 118,741 | 118,741 | 0.00% |
| zlib binary, 3,072 output bytes, three calls | 28,422 | 43,453 | 78,563 | 50,008 | 36.3% |
| zlib log, 3,072 output bytes, three calls | 41,191 | 62,940 | 82,615 | 68,469 | 17.1% |

Alignment alone improves the codec cases by up to 36.3%; the largest mailbox regressions in unaffected cases are below 0.3%. Combining alignment and the mailbox path reduces LZ4 binary latency from 43,315 packed-staged to 25,294 cycles (41.6%) and zlib binary from 83,690 to 50,008 (40.2%). Aligned mailbox versus aligned staged improves complete operations by 1.1–13.1%. These effects are not additive percentages. The simple gate control measures 60 warm protected versus 31 direct cycles: the earlier roughly 4K-cycle toy result was an entire operation, not a fixed per-call hardware toll.

The fast RV64 wrapper frame is 320 bytes versus 8,512 in the original `2c0fbaff` source with the same compiler/flags. This saves 8,192 bytes in that function frame, not total instance memory or complete call-chain peak. The staged helper keeps its capacity-sized packet out of the fast frame.

## Evaluation scope and method

Unmodified jsmn parses configuration-shaped JSON; LZ4 and zlib decode repetitive log-shaped and deterministic incompressible data; BLAKE2s computes unkeyed one-shot/incremental digests. Cases cover 64/512/3,072-byte messages/outputs. Python json/hashlib/zlib and exact original bytes supply independent oracles. JSON reuses private token storage; zlib uses 40,048 bytes of a private 64 KiB arena and inflateReset reuses allocations. The four-call digest transaction includes reset, two updates and final; the three-call zlib transaction includes reset and two input chunks.

The target interval includes the common API, every call in the operation, packing, protected entry, private dispatch, library work, reply validation and output publication. Output preparation and oracle checking are outside the interval. Init covers service initialization after loading/mapping/descriptor construction, so it is not complete instance-startup cost. Init fields use each backend’s initialization boundary; their difference is not a loader/transport-cost estimate. First is the first operation after selecting a fixture/path, not a guaranteed cold-hierarchy or fresh-instance condition. Path order is fixed within each image; library order rotates across program trials. Warm medians use the upper-middle sample and p95 uses nearest rank. Raw core-wide CSR 0xcc0 cycles are not converted using an assumed FPGA frequency.

Physical measurements use the accepted integer-only two-physical/four-logical-context PYNQ-Z2 route: top `a0d6756c`, RTL `2d744151`, bitstream `b78b54c3`, reviewed runner `2dd9c411`. Exact full hashes are retained in the evidence manifest. There is no seL4 software in these tests. Native and FPGA measurements are separate experiments; different processors/environments preclude a hardware-versus-process speedup claim.

Comparing three paths within each bare-metal FPGA trial shows that the in-domain runtime already incurred 53.5–79.7% of the extra cycles of a protected library operation over a direct handler call. This range covers all 63 workload/trial pairs. [Runtime overhead accounting](results/alignment/runtime-premium/README.md)

Native checks cover the same 21 operations through handler, direct runtime and isolated process. Three trials each use 128 per-operation samples and an adaptive batch lasting at least 20 ms with no clock calls inside the batch, caller/worker pinned to one allowed CPU. The host clock floor is about 9 microseconds, so small-call percentiles cannot resolve runtime overhead; no timer value is subtracted. Reported native comparisons use the median/range of three batch averages. For example, final 3 KiB JSON costs 12,780 ns through direct runtime versus 98,660 ns through the process; the complete four-call digest costs 8,637 versus 305,374 ns. Shared-host contention/frequency/cache state remain uncontrolled. Native init includes spawn/dlopen; direct init excludes dlopen.

## Reproduction and evidence

```sh
make -C software -f Makefile.runtime BUILD=/tmp/prpc-check test check-libraries
# Repeat the benchmark with trial 0, 1 and 2; native path order rotates.
/tmp/prpc-check/library-bench /tmp/prpc-check/prpc-worker /tmp/prpc-check 128 0
python3 testing/check_library_results.py software/results/alignment/library-native-trial{0,1,2}.log
python3 testing/build_library_board_images.py --output /path/to/board-images
# Summary/figures require matplotlib; the runtime does not.
python3 testing/summarize_library_evaluation.py \
  --session logs/protected-library-evaluation-20261120/fpga-alignment-session1 \
  --native software/results/alignment/library-native-summary.json --output software/results/alignment
```

`testing/run_library_board_session.py` takes exact image/package/bitstream identities and holds an exclusive flock on the existing `/home/coyang/fpga-artifacts/pynq-session.lock` across uploads, overlay loading, tests and recovery. It never creates/deletes/replaces the reservation file. All three sessions acknowledged this reservation. The repository staging/overlay/serialized runners retain the board-side `~/bp-logs/.control-program.lock`. Busy reservations return 75 before board interaction; unsuccessful launched runs stop the suite and recover before release. The accepted alignment session released its reservation after clean completion.

Board images must request ordinary machine-mode startup: BP_FPGA_PROGRAM omits the simulator's DRET step, so NBF debug entry is incompatible. This was established with identical ELFs differing only in three debug pulse/fence records. A separate verdict-parser false negative was corrected to accept both CORE PASS and CORE[0] PASS; failed-attempt transcripts/recovery remain retained, and contribute no library timing samples.

Current artifacts are under `results/alignment/`: `library-fpga-summary.{json,csv}`, `fpga/` raw transcripts/sample reports, `library-fpga-evidence.json`, native trial/summary/environment records, sanitizer/functional logs, `stack-usage.txt`, and the exact memcpy disassembly. `library-alignment-gain.{pdf,svg,png}` shows paired layout comparisons; `library-fpga.*` shows all six paths and `library-native.*` shows the separate process experiment. Figure error bars span the three observed trials; they are not confidence intervals. Durable exact ELFs/NBFs and native binaries are in `logs/protected-library-evaluation-20261120/accepted-images-aligned/` and `native-aligned/`, pinned by tracked manifests.

Historical evidence stays distinct: `cb1a1fb9`/`results/library-fpga*` is the complete four-path ABI-2 baseline (16,128 warm operations); `2c0fbaff`/`results/rv64-runtime*` is the original traced toy runtime; `98a8585b` records the caller-owned sequence correction. Early native batches that were too short are retained under the ignored evidence directory and excluded from accepted summaries.

Those library-operation results establish a reusable bounded runtime and a software cost reduction across unmodified stateful libraries with small adapters. They do not by themselves establish application speedup. Transparent arbitrary C pointer/global-state interfaces, a production loader, free/realloc, and resumable blocking/nested hardware execution remain explicit gaps.

## Same-platform complete application comparison

The [compressed access-log application](applications/log_report/README.md) uses unchanged zlib behind the same runtime, with parsing and JSON reporting in the caller. The [BP-RPC-002 evidence](results/application/README.md) contains 48 complete physical jobs on the same FPGA and pinned OS, comparing real hardware RPC against conventional separate-process Call/ReplyRecv. The runtime itself remains independent of seL4; the OS is an evaluation carrier. No shared hardware ABI or RTL changed.

The complete interval includes caller creation, actual input copying/mapping, fresh worker creation, initialization/binding, all decoding/parsing/report generation, finalization, unbinding and both process teardowns. Four same-code images rotate mode order using one initialized data word. Narrow IPC and hardware use matched 1 KiB input / 2 KiB output chunks; wide IPC gets 8 KiB / 32 KiB. The wider case is slower on this target, so narrow IPC is the fastest tested conventional baseline. Input is memory-resident; OS boot and external input I/O are excluded.

Median per-trial complete-job savings versus narrow IPC are 1.61% for the 256 KiB prefix and 3.28% for the 1 MiB prefix, with observed ranges 1.26–1.87% and 3.20–3.65%. The 64 KiB case spans -23.31% to +19.26% because the first caller/input lifecycle interval of each boot is much shorter; it supports no dependable small-job speedup claim. Processing alone improves by approximately 5%, while lifecycle costs dilute the complete-job benefit. These modest end-to-end gains are distinct from the approximately 40% improvement over our older runtime layout. One trace/library pipeline does not establish broad application speedups or amortized long-lived-worker performance.

## Persistent caller and worker comparison

The [BP-RPC-003 comparison](results/persistent/README.md) reuses the same caller, isolated worker, initialized zlib state and input/mailbox mappings for eight complete requests, equally for hardware and conventional IPC. Each request resets the stream, decodes/parses the full input and renders/verifies its report. Initialization and finalization occur once per lifetime; the primary total starts before caller creation and ends after caller/worker/input cleanup. New one-request controls run in the same binary as the eight-request sequences, while the earlier fresh-worker archive remains unchanged. No runtime, library, kernel mechanism or RTL change is required for reuse.

All 96 physical lifetimes and 432 reports pass across four order rotations, including 24,348 hardware and 26,016 ordinary IPC calls with no fallback. The private zlib allocation stays at 40,048 bytes. At eight requests per lifetime, hardware reduces lifecycle-inclusive cost per request by a median 3.79% for 256 KiB and 4.42% for 1 MiB versus narrow IPC, the fastest tested conventional profile; observed ranges are 3.73–3.87% and 4.41–4.47%. The 64 KiB range includes an 8.49% regression and supports no dependable amortized speedup claim.

For 1 MiB, cost per completed request changes from 70.731 to 50.421 million cycles with hardware and from 72.997 to 52.763 million with IPC when moving from one to eight requests per caller/worker lifetime. Median paired amortization savings are 28.70% and 27.73%, respectively. This reuse benefit applies to both transports; hardware's additional benefit remains approximately 4.4%. Later validated complete-request intervals improve by approximately 4.7% and are reported separately, with no discarded warm-up. These intervals include verification/bookkeeping and exclude once-per-lifetime costs, so they do not replace the primary complete total divided by eight.

Source review also identifies a carrier-specific lifecycle difference: the delegated 4 MiB untyped pool skips a full reset for the first caller but resets on later use after capability revocation/copy. The configured reset includes 16,384 clear chunks, preemption checks and a fence. Its exact contribution to the observed first-caller timing difference was not instrumented. This loader policy limits generalization of startup/amortization numbers. The experiment uses identical cached input, one owner and bounded sequential requests; eight is the tested lifetime, not a new limit on the number of bounded calls. OS/carrier bootstrap and external input I/O are excluded. Arbitrary blocking, nesting, concurrency and unbounded handlers remain open.
