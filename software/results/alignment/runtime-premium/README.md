# Where the bare-metal library-call overhead appears

Across all 21 library operations and all three trials per operation, **53.5–79.7% of the extra cycles over calling the handler directly were already present when the public runtime ran in the caller's own domain**. This was measured on BlackParrot without seL4. The four libraries are jsmn, LZ4, BLAKE2s and zlib.

For each workload in each FPGA transcript, compare the warm median of 64 operations on three paths. The first invokes the handler directly. The second uses the runtime while staying in the same domain. The third uses the aligned mailbox to invoke the library through the hardware-protected boundary. The reported share is (second minus first) divided by (third minus first). The denominator is extra cycles over direct invocation, not all cycles spent processing the request. The benchmark ran paths in a fixed order. This comparison includes any path-specific differences in code execution and memory behavior.

For example, in the first 3 KiB zlib log-output trial, direct invocation took 41,191 cycles, the in-domain runtime took 62,940, and the hardware-protected operation took 68,469. Of the 27,278 extra cycles over direct invocation, 21,749 appeared on the in-domain runtime path. This identifies the public runtime as a place to investigate. The experiment does not isolate a particular copy, validation step or instruction.

The bare-metal results establish portability and operation-level costs. Conventional same-board process IPC is evaluated separately in the seL4 experiments. Recompute paired.csv with testing/library_runtime_premium.py from the checkout root. The script checks the physical pass verdicts and recomputes sample quantiles from all twelve bare-metal transcripts. [Paired cycle counts](paired.csv) · [Raw board transcripts](../fpga) · [Target benchmark](../../../../testing/prpc_target_libraries.c)

## Does the reply need to move inside the packet?

A native control ran the 21 complete operations with two buffer layouts. In 15 cases the existing layout placed the output after the input, and the runtime moved the entire produced output to the beginning of the reply packet. Placing the output first eliminated that move in all 15 cases. The other six had no such move. For a 3 KiB zlib log decode, the existing runtime requested 3,541 bytes of copying, 3,072 of moving and 6,657 of clearing. The output-first control requested 3,541, zero and 6,648 respectively. Input validation, output length checks and the independent application oracle ran in both layouts.

The native harness counts bytes explicitly passed to memcpy, memmove and memset in the common runtime source during one verified operation after warmup. It excludes compiler-generated transfers, the adapter shims, library internals and hardware transport. Counts are neither physical bus traffic nor elapsed cycles. The two experimental shims agree on the buffer order while preserving the original library interface. Deploying a different wire layout would require matching support at both ends. The shipping protocol was unchanged.

[All 42 layout/operation observations](byte-counts.csv) · [Reproduction script](../../../../testing/library_payload_costs/run.sh)

A subsequent bare-metal FPGA comparison measured the two layouts with LZ4 and added the optional output-first form to the adapter. [Complete-call timing](lz4-layout/README.md)
