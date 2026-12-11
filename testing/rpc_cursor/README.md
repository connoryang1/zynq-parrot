# Stateful index cursor control

Each request obtains one key from a range scan. Two cursor fields, a leaf pointer and a slot, locate the next key. Seventeen linked leaves have eight keys each. The links visit leaves in a different order from their memory allocation. Both implementations use the same cursor step and check each response against an independently computed key. The first valid key is zero, and a separate presence flag distinguishes it from the two end-of-scan responses.

The fixed callback receives a pointer to private cursor state on every request. The resumed loop owns its cursor across calls to the reply checker. In the [RV64 control disassembly](control.disasm), s1 holds the current leaf and s0 the slot across an ordinary call to checked_reply on the within-leaf path. The fixed callback can update just the fields that change.

Both the native GCC sanitizer build and RV64 GCC 15.2.0 O3 under QEMU user mode returned all 136 keys in order. These controls use ordinary C calls in one address space. Protected-call timing requires connecting the two services to fixed and resumable entry, checking the linked target's register use again, and validating all returned keys on the physical run.
