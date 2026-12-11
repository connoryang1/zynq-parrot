# Caller state across a B+tree lookup

This is a static inspection of the linked RV64 seL4 test ELF used in the binding-renewal build. The selected path is a successful lookup followed by another key in the same request. The ELF SHA-256 is `9d977f1872bab1af57895f93e46b5a3bcd31420d10827f6cd79065dcca1b3856`. The [two linked functions](caller.disasm) are from GNU objdump -d on apps/sel4test-driver/sel4test-tests/sel4test-tests.

At 0x12adc the application calls protected_rpc_call_words. Its loop keeps these values in integer registers across that call.

| Registers | Values used after return |
| --- | --- |
| s0, s1 | Current key and output pointers |
| s3, s4 | End of key range and binding context pointer |
| s2, s5, s6 | Constants 3 (operation), 1 (completion check), and 2 (message length) |

The next loop iteration consumes all seven without reloading them. The three constants could be recreated cheaply in a different implementation. At 0x213f0 the checked wrapper executes pcall and immediately uses a6 as the address for storing the returned message. The application registers above remain untouched in the wrapper. The stack pointer is also needed for normal execution. The wrapper has already saved its return address on the stack. The argument, result, and metadata registers belong to the message ABI.

This establishes at least five nonconstant caller data values in registers across the hardware transfer on this path (four in the loop and one in the wrapper). A sensitivity experiment can preserve just those five, or include the three constants. Saving all eight RV64 values to a caller-private frame and restoring them would issue eight stores and eight loads, touching 64 bytes of stack space. That is an instruction and footprint count. Cache behavior and latency require measurements. The observations apply to this linked loop and do not determine how many registers a different runtime must save or clear to enforce isolation.

## Paired FPGA measurement

On the r3 PYNQ-Z2 image, a single guest binary ran the same 64 measured B+tree requests (288 lookups) with and without explicitly saving and restoring s0–s6 and a6 across each call. Each variant ran first twice in four neighboring pairs on one guest boot. All eight runs matched the direct implementation's checksum. Both variants use the same stack adjustment, mode load, two conditional branches, call instruction, register banks, and service. The branch directions differ. Adding instrumentation also moved the call into an out-of-line function in both variants.

The median of the four paired differences was 16.2 additional cycles per lookup, or 1.42% of measured request processing. The pair differences ranged from 14.5 to 21.0 cycles per lookup. This measures the marginal cost of warm caller spills on this board. It does not include server-side register management, register clearing, kernel entry, or a replacement hardware mechanism.

[Guest transcript](fpga-boot1.log) · [Emitted wrapper](spill-wrapper.disasm) · [Experiment patch](experiment.patch). Apply the patch to revision 2d6abed0c and rebuild the binding-renewal guest. Run `python3 summarize.py fpga-boot1.log` to reconstruct the pairs. Guest NBF SHA-256 was `28a438bff5784be954389ba5ed0d69f807f33087264b0431fdcf317f98057583` and bitstream SHA-256 was `34d3f78ceca4c0c7354b09337a9034b04dbf7cafd34d4ac5662c260ca83c8032`.

## Replication against batched IPC

Three guest boots ran identical code across two physical board sessions. In each boot the IPC service processed all keys in one call per request. The checked RPC loop issued one call per key. Both produced the direct implementation's checksum. The median per-boot speedup against batched IPC was **1.197× without explicit saves** (range 1.192–1.205×) and **1.181× with saves** (1.174–1.185×). The median spill overhead across boots was **16.55 cycles per lookup**, or **1.45%** of end-to-end processing. Each boot used one earlier IPC measurement for both speedup ratios, so any backend-order effect is shared. Save-mode order was counterbalanced within each boot.

The explicit caller spills left a measurable speedup on all three boots. Both modes retain hardware register banks, so the experiment leaves the total benefit of banked state and the separate contribution of kernel bypass unresolved. [Per-boot results](paired-boots.csv) · [Second guest transcript](fpga-boot2.log) · [Third guest transcript](fpga-boot3.log). Recompute with `python3 summarize.py fpga-boot*.log`.

## What the measured server keeps between calls

The checked B+tree backend in the four-key-IPC comparison uses a fixed service entry. Each invocation starts a fresh C frame. The linked entry transfers the installed caller badge and jumps to the wrapper. The wrapper loads the handler and cookie from the configured thread pointer, places the four payload words on its stack, calls the handler, and passes the reply to the protected return routine. Immediately after that routine the wrapper has only a wait loop. The next lookup starts at the fixed entry. [Linked server instructions](fixed-server.disasm) · [Fixed-entry and thread-loop source](../../src/protected_rpc_blackparrot_server.c)

The server's durable B+tree state is in its address space. The linked map places the 16,384-byte key array at 0x280b0, the 16,384-byte value array at 0x240b0, the 1,024-byte inner index at 0x2c0b0, the 64-byte root at 0x2c4b0 and the initialization flag at 0x23c68. Each lookup begins at the root. There is no cursor or suspended traversal carried to the next invocation in a general-purpose register. This matters for the paper: the measured speedup demonstrates a cheap protected transfer to a prepared service. Skipping the save and restore of a live server-side traversal cannot explain this workload's gain. The bank can still preserve the caller during execution, and translation and cache state may still matter. An experiment quantifying the benefit of *retaining server application registers across requests* needs a resumable server with values genuinely live across its reply.

The rebuilt, stripped server ELF was 78,336 bytes, SHA-256 `fe637362780e7c6615f1e46f100890c1a0462aec811b76e8d941d3a9f754b31a`. Its full contents matched the recorded four-key-IPC guest image, NBF SHA-256 `01970877928629b075787d0f0fa4fab158f894cbaa9b74227ef10e494898d33c`, starting 4,018,480 bytes from physical address 0x80000000 in the reconstructed NBF memory. Adding a linker map to the same link command reproduced the stripped ELF byte for byte. This is a static inspection of the accepted guest, not a new cycle measurement.
