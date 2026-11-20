This runtime lets a C application keep its control flow while calling a stateful library in a separate protection domain. It adds lifecycle, checked scalar/buffer arguments, bounded arenas, callback brokering, and explicit failure outcomes above the existing one-pair protected call gate. The native Linux backend runs ordinary shared libraries in an exec-created worker; the BlackParrot backend uses the existing descriptor and call/return instructions without seL4 or RTL changes.

## Build and use

From the repository root:

```sh
make -C software -f Makefile.runtime test
make -C software -f Makefile.runtime bench
/tmp/prpc-build/text-client /tmp/prpc-build/prpc-worker /tmp/prpc-build/text-plugin.so 'Hello library'
```

The example prints `HELLO LIBRARY`. Supply absolute worker/plugin paths for predictable loading. The native backend requires Linux `/proc/self/fd`, Unix `SOCK_SEQPACKET`, `posix_spawn`, and `dlopen`; it was built with GCC 9.4 and glibc 2.31. Include `prpc.h` and `prpc_process.h`, open the library once, invoke it repeatedly, and close it when done. `examples/text_client.c` is a complete application; `examples/text_plugin.c` shows the small wrapper around ordinary C/libc work.

A plugin exports `const prpc_plugin prpc_plugin_v1` with `init`, `invoke`, and optional `fini` hooks. Initialization receives a copied configuration blob and constructs service-private `context->state`. Invocation receives four integer words, a method number, up to four local buffer views, and four result words. An adapter may shorten an OUT/INOUT view to its produced prefix; `result.sizes` reports those lengths and caller tails remain unchanged. No caller pointer or function pointer crosses the wire. Caller buffers must remain valid through the whole call, including callbacks; plugin buffer views must not be retained after invocation. Multiple application-facing typed wrappers can share the same plugin instance; wrappers do not need to restructure the application around a server loop.

## Implemented contract

| Capability | Semantics |
| --- | --- |
| Initialization | Exactly one successful initialization per instance; calls before init are rejected. Failed initialization is terminal and returns the plugin's status separately. Native startup includes a fresh exec and normal dynamic-loader initialization. |
| Persistent state | Opaque pointers remain private to the plugin. State persists across successful calls and application errors. Close runs `fini` once when healthy. Reopening reconstructs state from configuration; it never transparently replays requests. |
| Scalars and buffers | Four 64-bit words, four buffers, 8,192 total payload bytes. Buffer flags are IN, OUT, or IN\|OUT. Input is copied; output-only bytes start zeroed. Overlapping caller buffers, result/buffer aliases, overflow, invalid flags, oversized packets, reply capacity/direction changes, and stale envelopes are rejected. A caller-owned sequence detects replayed envelopes; it cannot prove that a malicious service computed a fresh or correct result. Pointer graphs need an application serializer. |
| Output publication | All reply spans are checked before copying any result buffer. Output prefixes are published only on transport success and service status zero. IN-only data is omitted from invoke replies. An application error can still change private state and return result words. |
| Allocation | Zero-filled, aligned bounded bump arenas. Native supplies 64 KiB persistent and 64 KiB scratch. Scratch is erased/reset after each dispatch; persistent is erased on graceful close. No individual free/realloc: reuse persistent objects or recreate the instance. Ordinary native `malloc` remains available through libc, with its normal process-wide limits; arenas do not impose a whole-process memory quota. |
| Callbacks | Native brokers up to eight synchronous scalar callback requests per operation, including init/fini. The host authorizes each numeric operation. No host pointer is passed to the plugin. Reentry/close on the same busy handle returns BUSY; the callback must return promptly. BlackParrot returns UNSUPPORTED because the one-pair mechanism cannot suspend/resume an arbitrary callback stack. |
| Faults and revocation | No automatic retry or fallback. A crash, timeout, malformed completion, or committed hardware failure quarantines the binding; later calls return REVOKED. Previously completed callback/external effects are not rolled back. |

`prpc_process_call` returns the transport status; `prpc_result.service_status` is the library's independent application status. Results are cleared before an attempted call. NOT_STARTED is precise only for a failed native launch or the architectural BlackParrot outcome. A native channel failure after queuing work, TIMEOUT, COMMITTED_FAILED, or PROTOCOL means execution may have happened. Reopen/rebind and explicit application recovery are the only way forward.

Use a single owning thread for each instance and serialize all access, including open/close. BUSY detects callback reentry; it is not a multithreaded locking API. The application must retain SIGCHLD disposition and ownership of the worker: do not use SIG_IGN/SA_NOCLDWAIT, reap its PID elsewhere, or change those rules while an instance lives. Open rejects an already incompatible SIGCHLD disposition. The runtime owns that child until `close` reaps it.

Native memory isolation starts from exec, avoiding inheritance of the application's address space. The worker removes unrelated file descriptors before loading plugin constructors, receives an empty environment, disables core dumps, and has a separate process group for cleanup. This provides process memory/fault containment under the same UID. It does not restrict filesystem, network, signals, syscalls, or other same-UID resources; an adversarial-plugin sandbox requires additional OS policy.

The native timeout is an absolute deadline across each socket exchange and its callback exchanges. It does not preempt arbitrary host callback code, bound `posix_spawn`, or bound kernel process cleanup. Native plugins may block or loop until the deadline, after which their process group is signaled for termination; `close` reaps the child and releases its resources. Supporting arbitrary blocking/preemption on BlackParrot remains open. External side effects and plugin destructors cannot be safely completed after a fault, so `fini` is skipped on poisoned instances.

## BlackParrot embedding

`prpc_blackparrot.h` defines a gate adapter, full-call wrapper, fixed-entry trampoline, and server dispatcher. A privileged embedding environment still owns address-space construction, executable loading, page authorization/prefaulting, stack/GP/TLS setup, descriptor v2 installation, generation tokens, fault-record access, revocation, and scrub. This runtime does not provide a Linux driver or change the descriptor ABI. `bp_protected_rpc.h` and every `sel4/` source remain unchanged.

Map a packet-sized mailbox into the paired domains at their own local addresses. The default packet is 8,312 bytes, requiring three 4 KiB pages; the integration test reserves a fourth page for its monitor report. Put `prpc_blackparrot_server`, `prpc_server`, persistent/scratch arenas, and the packet snapshot in server-private pages. Initialize `prpc_blackparrot_current` to that private binding before committing the descriptor. `PRPC_BLACKPARROT_EXTERNAL_BINDING` lets an image supply a statically initialized definition. The entry preserves TP for a real loader's TLS and restores the stack before returning. Only the validated header and used payload are copied; unused capacity stays untouched. Reply envelopes may shrink within the validated request capacity. Four gate arguments carry mailbox offset, request capacity, software wire ABI 2, and zero; the unchanged hardware descriptor still carries four request words and one acknowledgement word. That acknowledgement now reports the exact reply envelope length, independently checked against the private header. Plugin registration remains ABI 1.

The server validates the complete range, takes a private request snapshot, dispatches ordinary C code, and writes back the reply. The caller validates every reply direction/length against its saved request before publishing outputs. The common path marshals directly into the mailbox, snapshots only the reply header privately, and publishes from the inactive peer's mailbox. A retained staged-copy path handles unaligned or aliased mailbox storage and provides a matched comparison. Mailbox aliases are shared protocol storage, so private-buffer immutability/publication guarantees do not extend to them. Result objects must not overlap user buffers; invalid aliases are rejected before writing either. Only the paired domains should access the mailbox; this is copied-message semantics, not concurrent access to application data. The synchronous backend supports one caller, one server, one in-flight call, bounded nonblocking handlers, and no nested calls/callbacks. Existing descriptor-v2 synchronous faults terminate the generation. A host-provided packet cannot authorize a new entry point or service pointer.

For the cross-compile gate:

```sh
make -C software -f Makefile.runtime check-rv64 RISCV_CC=/path/to/riscv64-unknown-elf-gcc
```

The end-to-end target test is `mt_protected_library_runtime_test`. It independently links the common runtime and exact text plugin with newlib libc at actual U-mode addresses, materializes BSS, derives RX/RW mappings from those exact ELF symbols, installs separate Sv39 roots/stacks, and measures complete calls using core-wide CSR `0xcc0`. It checks private state, buffer results, application-error publication, allocation exhaustion, callback rejection, precise fault completion, terminal retry, exact privileged fault PC/cause, and revoke. GP/TLS are unnecessary for this selected libc subset; that does not establish general loader/TLS support.

```sh
make -C testing run-mt_protected_library_runtime_test NUM_THREADS=2 NUM_CONTEXTS=4 TRACE=1
```

Physical validation must use the repository's serialized board runner while holding an exclusive `flock` on `/home/coyang/fpga-artifacts/pynq-session.lock` through uploads, reset, overlay loading, tests, and recovery. Never delete or recreate that lock file. Retain the board-side `~/bp-logs/.control-program.lock`; it protects only program execution. All three sessions have acknowledged the common session lock; the session runner in `testing/run_library_board_session.py` holds this reservation across staging, execution and recovery.

## Measurements and evidence

`results/native-runtime-20261120.log` records complete native operations on x86_64 host `blackparrot1`, GCC 9.4 `-O2`, caller/worker pinned to one allowed CPU, 512 per-call samples plus a separately bracketed 512-call batch. Function, direct-runtime, and process paths invoke the exact same plugin and verify results/state. The process path includes packing, socket exchange, private dispatch, reply validation, and copy-out; the callback case includes the broker round trip.

The retained native batch averages are 123,353 ns for an empty process call, 133,294 ns for a 1 KiB transform, 135,834 ns for a 4 KiB transform, and 342,030 ns for one callback operation. The corresponding direct-runtime batch averages are 112/2,986/6,519/74 ns. These are one noisy host run, not BlackParrot-cycle measurements or universal performance claims. Per-call CLOCK_MONOTONIC_RAW timer control alone has a 12,012 ns median, making tiny direct-call percentiles unsuitable for comparing runtime overhead; no timer value is subtracted. The batch measurements avoid a timer inside each iteration. Process startup includes spawn/dlopen/init; direct initialization excludes dlopen. Cache state, CPU frequency, and system contention are uncontrolled. Initialization, first call, raw percentiles, batch totals, and rates are retained rather than hidden behind an inferred switch cost.

`results/rv64-runtime.log` records accepted two-resident/four-context traced simulation on BlackParrot `1500f7b6bf82f50d828489bbfb1c9b2ee672f179`. A 64-byte input/output transformation measures 4,375 initialization cycles, 6,210 first-call cycles, and warm median/p95 3,800/3,977 cycles. The exact handler through the direct runtime measures 2,628/2,713 warm median/p95 cycles. The 1,172-cycle median difference includes the protected transition, shared/private packet copies, range/shape validation, and fixed-entry dispatch; it is not the bare call-gate cost. The existing v2 control remains 397/60 protected first/repeat cycles and 250/31 direct cycles. The strict checker accepts guest/core/host PASS, including its documented GPIO teardown exception. Exact ELF/NBF/FST and simulator hashes are in `results/rv64-{baseline,runtime}.sha256`; durable artifacts are under `logs/protected-library-runtime-20261120/`.

The target defaults to 64-byte input and output; set `PRPC_TARGET_BYTES=1024` in the testing command for a larger payload (maximum 2,048 in this 32 KiB-stack test). Image compilation is forced when selecting a size to avoid stale flag combinations. The target uses 16 warm samples and the upper-middle median. Its nearest-rank p95 is the sample maximum. Physical FPGA measurements remain separate from simulator cycles.

## Development findings

- The available glibc lacks `posix_spawn_file_actions_addclosefrom_np`; descriptor cleanup therefore runs in the freshly exec-created worker before `dlopen`. A closed-standard-stream regression covers descriptor-number collisions.
- The local execution sandbox denies Unix socket sends with EPERM. Native process tests/benchmarks ran with approved local-process execution outside that sandbox. LeakSanitizer likewise required that execution mode; its sandbox ptrace failure is not a sanitizer pass.
- A first simulator build ran out of real disk space. The sandbox's apparent temporary-memory mount did not describe the external compiler's filesystem. Only this task's generated files were moved to verified `/dev/shm` capacity; a fresh traced build was started there and confirmed successfully before simulation. No result from the failed build is accepted.

The most valuable remaining work is a production loader/OS binding for the common BlackParrot runtime, private per-object allocation with free/realloc or generation handles where applications need it, and a resumable continuation protocol for callbacks/blocking. Those require explicit lifecycle/scheduling semantics; the current gate cannot make them transparent by itself.

The follow-up evaluation on `experiment/protected-library-runtime-evaluation` corrects the original adapter's permanently zero sequence. The binding now owns a monotonic sequence and rejects replayed envelopes; this does not authenticate a malicious service's result. Native timeout signals the worker immediately, and `close` performs reaping. Historical source/binary/measurement manifests above describe the original `2c0fbaff` checkpoint; new evaluation artifacts are named separately.

## Real-library evaluation

The evaluation branch adds a common `prpc_client` handle. An application wrapper can use the same call across native and hardware backends:

```c
prpc_buffer buffers[] = {prpc_input(encoded, encoded_bytes), prpc_output(decoded, capacity)};
prpc_result result;
int transport = prpc_invoke(&library, 1, NULL, buffers, 2, &result);
/* Check transport, service_status and the library result before using
   result.sizes[1] valid bytes. Backend construction remains separate. */
```

The four adapters in `examples/libraries/` use unmodified jsmn, LZ4, BLAKE2s reference, and zlib implementations. Native functional checks cover 21 operations through the same handler, direct runtime, and isolated process. JSON uses private reusable token storage; the codecs produce bounded output prefixes; incremental hashing carries private state across four calls; zlib carries stream state and uses 40,048 bytes of a 64 KiB private arena, with ordinary allocator callbacks staying inside the service. A complete streamed hash transaction takes four calls and a two-chunk zlib transaction takes three; rows explicitly count the whole transaction.

```sh
make -C software -f Makefile.runtime check-libraries
make -C software -f Makefile.runtime bench-libraries
make -C testing run-mt_protected_library_workloads_test PRPC_LIBRARY=json TRACE=1
```

Native timing uses 128 per-operation samples plus an adaptive batch lasting at least 20 ms, with no clock calls inside the batch. This host's clock-call floor is around 9–10 microseconds, so tiny direct-call percentiles are not a reliable overhead estimate. Early 128-operation batches were too short for small direct operations; those draft rows are retained separately and excluded from final comparisons. The final native comparison must use repeated trials and batch averages, with host timings kept separate from target cycles.

The RV64 compiler reports a 320-byte frame for the new fast call wrapper versus 8,512 bytes for the original `2c0fbaff` wrapper using the same compiler/flags. This is a wrapper-frame comparison, not total process memory or complete call-chain stack use. The staged path retains its capacity-sized buffer out of line. The first V2 smoke preserves functionality but measures 3,892 warm cycles versus the original 3,800 for the toy operation; this is not a demonstrated total-latency win. Real-library staged/mailbox comparisons are being measured in the same final image.

This evaluation focuses on runtime cost, API burden, and ordinary-library functionality. The adapters contain 35/18/30/50 physical source lines for JSON/LZ4/BLAKE2s/zlib, including includes and registration; upstream sources are unchanged and pinned by hash. This establishes bounded library-operation compatibility, rather than full application integration, general pointer-graph/TLS compatibility, or end-user application speedups.

Three final native trials each validate all 63 operation/path rows. `results/library-native-summary.json` reports the median and range of three adaptive-batch averages; `results/library-native.pdf` and `.svg` are standalone figures generated by `testing/summarize_library_evaluation.py`. The final trials ran without this task's simulator/compiler workload, but shared-host activity remains uncontrolled. Selected complete-operation batch averages (nanoseconds; median of three trials) are:

| Operation | Same handler | Direct runtime | Isolated process | Calls per operation |
| --- | ---: | ---: | ---: | ---: |
| JSON configuration, 64 bytes | 367 | 442 | 77,037 | 1 |
| JSON configuration, 3,072 bytes | 12,040 | 12,169 | 93,804 | 1 |
| LZ4 log decode, 3,072 output bytes | 391 | 824 | 97,093 | 1 |
| Incremental hash, 3,072 bytes | 8,292 | 8,398 | 282,868 | 4 |
| zlib log decode, 3,072 output bytes | 4,705 | 5,282 | 213,655 | 3 |

These process measurements show a substantial transport cost for short operations. They motivate a lighter hardware transport, but do not measure its speedup: the processors and execution environments differ. The incremental rows also expose a generic design limit: repeated protected calls can dominate small updates; callers should choose useful transaction sizes, and the runtime should not silently coalesce state-changing operations.

The first FPGA session reached the hardware control's 120-second deadline after CRT markers, without a guest verdict. No library measurement was started or accepted. The board was power-cycled, startup readiness verified, and the exact overlay reloaded before releasing the session reservation. `logs/protected-library-evaluation-20261120/fpga-session1/session.json` retains the exact package/runner/images and recovery evidence. The cause is not established; physical measurements remain pending.

Target `init` covers service initialization through the runtime after image loading, mapping and descriptor construction; those privileged setup costs are excluded and must not be presented as complete instance startup. The native process `init` includes spawn, dynamic loading and plugin initialization. `first` is the first operation for that fixture/path after selection, rather than a guaranteed hierarchy-cold call or a fresh instance for every hardware row. Output reset and oracle checking are outside each target timed interval. The timing interval includes the common API, all calls in the operation, marshalling, dispatch, service execution, reply checks and output publication.

The practical API benefit is that internal library pointers and allocator callbacks remain private. Only arguments at the application boundary need flat buffers or scalar handles; a zlib `z_stream`, parser token array or incremental hash context never has to be serialized back into application memory. Call sites can retain ordinary synchronous control flow through small typed wrappers over `prpc_invoke`. This is still an adapter API: it does not transparently preserve arbitrary C pointer arguments, global variables shared with the host, callbacks into arbitrary application code, or general nested execution.

Reproducibility commands for the retained native data are:

```sh
make -C software -f Makefile.runtime BUILD=/tmp/prpc-final-check test check-libraries
# Repeat for trial 0, 1 and 2; each rotates the path order.
/tmp/prpc-final-check/library-bench /tmp/prpc-final-check/prpc-worker /tmp/prpc-final-check 128 0
python3 testing/check_library_results.py software/results/library-native-trial{0,1,2}.log --summary software/results/library-native-summary.json
# Figure generation requires matplotlib; runtime/build/test code does not.
python3 testing/summarize_library_evaluation.py
python3 testing/build_library_board_images.py --output /path/to/board-images
```

The board-session helper accepts an exact verified package, bitstream hash and image manifest. It opens the existing common reservation file without creating it, obtains a nonblocking exclusive flock, uses the repository's staging/overlay/serialized-run helpers, and retains full remote transcripts plus recomputed sample reports. A busy reservation exits 75 before board interaction. A failed launched test stops the suite and recovers the board before releasing ownership. The ordinary-call control excludes the old test's extra malformed/legacy interface probes; it still checks successful direct/protected operation results and privileged completion.

The board startup mismatch is now confirmed by a same-ELF comparison. The ordinary-call control timed out with the debug-entry NBF, then passed with only the three debug-pulse/fence records removed. `BP_FPGA_PROGRAM` omits the simulator's DRET startup; its board image must request ordinary machine-mode entry. The corrected builder records that mode and the session launcher rejects incompatible manifests before any board interaction. No RTL or library code changed for this correction.

## Accepted physical complete-operation measurements

All 21 operations pass on the PYNQ-Z2 through the same handler, direct runtime, staged protected path and mailbox protected path. Three program trials each collect 64 warm samples per combination (16,128 complete operations in total), plus separately recorded init and first-operation measurements. Full transcripts, unsorted samples, independently recomputed quantiles, exact images and package/runner/bitstream identities are retained in `results/library-fpga/` and `results/library-fpga-evidence.json`. The accepted session is `fpga-session5`; the reservation was released after all runs passed.

The older accepted integer-only route uses two physical/four logical contexts and normal descriptor-v1 calls, with no seL4 software. These results qualify bounded normal operations on that exact route, rather than newer descriptor-v2 fault recovery. The matched gate control measures 60 warm protected versus 31 direct cycles; general runtime operations include substantially more software work. Selected complete-operation cycles below are medians of the three per-trial medians:

| Operation | Direct runtime | Protected staged | Protected mailbox | Mailbox reduction vs staged |
| --- | ---: | ---: | ---: | ---: |
| JSON, 64 bytes | 2,909 | 3,893 | 3,613 | 7.2% |
| JSON, 3,072 bytes | 74,114 | 77,069 | 75,808 | 1.6% |
| LZ4 binary decode, 3,072 output bytes | 35,303 | 43,218 | 39,061 | 9.6% |
| Incremental hash, 3,072 bytes, four calls | 114,948 | 120,442 | 118,387 | 1.7% |
| zlib log decode, 3,072 output bytes, three calls | 76,762 | 86,329 | 82,152 | 4.8% |

Across all cases the mailbox path reduces staged complete-operation latency by 1.1–10.8%. Its premium over the matched direct runtime ranges from 1.2% to 37.2%, depending on operation size and call count. These figures compare identical functions, inputs, verification and code images within each library; they do not establish whole-application speedups. Path order is fixed within each target image, first operations are excluded from warm quantiles, and library order rotates across program trials. Cycles are reported without an assumed FPGA clock conversion.

`results/library-fpga-summary.{json,csv}` contains every case, init/first/median/p95 values and trial ranges; `results/library-fpga.{pdf,svg,png}` contains the standalone figure. Reproduce the summary from the accepted session with `testing/summarize_library_evaluation.py --session logs/protected-library-evaluation-20261120/fpga-session5`. Native and FPGA figures are separate because their timing units and execution platforms differ. The unmodified library cases establish practical stateful interfaces for configuration parsing, log/binary decoding and incremental digest computation; a complete application and production loader remain additional integration work.

## Buffer alignment experiment

Branch `experiment/protected-library-runtime-alignment` retains the accepted packed-layout checkpoint `cb1a1fb9` and evaluates a general eight-byte alignment guarantee for nonempty plugin buffer views. Software wire ABI 3 changes only local envelope layout semantics; plugin ABI 1 and the hardware descriptor/RTL remain unchanged. All participating callers/workers/server images must be rebuilt together. Alignment padding is zero-filled and counts toward the 8,192-byte payload limit; a single 8,192-byte buffer remains supported. Views requiring greater alignment should be copied into an appropriately aligned private arena object.

`PRPC_BP_PACKED` is a measurement control that opts out of the default view-alignment guarantee. The target image includes function, direct runtime, aligned staged/mailbox and packed staged/mailbox paths so every library/input is compared in the same executable. Native functional/core/process and sanitizer checks pass, and all target images compile; the physical alignment comparison remains pending. This candidate is motivated by the SDK RV64 memcpy implementation, which uses byte copies when source/destination alignments differ, rather than by a codec-specific change.
