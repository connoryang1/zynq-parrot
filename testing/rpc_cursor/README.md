# Stateful index cursor control

Each request obtains one key from a range scan. Two cursor fields, a leaf pointer and a slot, locate the next key. Seventeen linked leaves have eight keys each. The links visit leaves in a different order from their memory allocation. Both implementations use the same cursor step and check each response against an independently computed key. The first valid key is zero, and a separate presence flag distinguishes it from the two end-of-scan responses.

The fixed callback receives a pointer to private cursor state on every request. The resumed loop owns its cursor across calls to the reply checker. In the [RV64 control disassembly](control.disasm), s1 holds the current leaf and s0 the slot across an ordinary call to checked_reply on the within-leaf path. The fixed callback can update just the fields that change.

Both the native GCC sanitizer build and RV64 GCC 15.2.0 O3 under QEMU user mode returned all 136 keys in order. These controls use ordinary C calls in one address space. Protected-call timing requires connecting the two services to fixed and resumable entry, checking the linked target's register use again, and validating all returned keys on the physical run.

## Protected transfer target

The FPGA target uses the existing protected-call ABBA harness. Each of four slots resets the cursor, checks the badge and NEXT request, and verifies all 136 keys and two EOF replies. Both entries run the same cursor step. Fixed entry loads and updates its state in memory. In the compiled resumable entry the next leaf and slot remain in t1 and a7 across the reply instruction. The caller times complete operations with the physical core counter. The benchmark uses separate Sv39 roots mapping a shared test image. It exercises the transfer mechanism independently of OS scheduling and worker lifecycle.

Build with `ZP_INSTALL_DIR=... NBF_TOOL=... bash testing/rpc_cursor/build.sh OUT` and analyze a completed board transcript with `python3 testing/rpc_cursor/analyze.py OUT/cursor.log`. The initial physical image targets the previously qualified thread-resume bitstream 15bdef20513ef9713fa871c4e03827159731764bc025b2215ddb297c613e932e. Its ELF SHA-256 is b6ad852ff791a5ae84f66e90a8d79d9bdff8fa93345dff267636c8a64cf49b56 and its NBF SHA-256 is 38ecb4b8f5db181c1b8d03c85a7cc52c97999f9c339b41aa58c753713364635a. These hashes identify the build; a passing transcript is required for timing results.
