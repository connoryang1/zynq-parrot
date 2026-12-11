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
