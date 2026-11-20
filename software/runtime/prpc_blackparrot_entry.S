/* Fixed-entry glue owns transport instructions; plugins remain ordinary C. */
.section .text.prpc_blackparrot_entry, "ax", @progbits
.option push
.option norvc
.option norelax
.balign 64
.global prpc_blackparrot_entry
.type prpc_blackparrot_entry, @function
prpc_blackparrot_entry:
    /* Four words: mailbox offset, length, software ABI, reserved zero.
     * a5 must encode exactly four request words. Keep TP available for TLS. */
    li t0, 4
    bne a5, t0, 1f
    li t0, 2
    bne a2, t0, 1f
    bnez a3, 1f
    mv a4, a1
    mv a3, a0
    lla t1, prpc_blackparrot_current
    ld t1, 0(t1)
    beqz t1, 1f
    ld a0, 0(t1)
    ld a1, 8(t1)
    ld a2, 16(t1)
    ld a5, 24(t1)
    /* Restore the initial stack before preturn; do not accumulate frames. */
    addi sp, sp, -16
    sd ra, 0(sp)
    call prpc_blackparrot_serve
    ld ra, 0(sp)
    addi sp, sp, 16
    bnez a0, 1f
    lla t1, prpc_blackparrot_current
    ld t1, 0(t1)
    ld t1, 24(t1)
    lwu a0, 64(t1)
    addi a0, a0, 120
    j 2f
1:  li a0, -1
2:  li a1, 0
    li a2, 0
    li a3, 0
    li a5, 1
    csrw 0x809, a0
3:  j 3b
.size prpc_blackparrot_entry, .-prpc_blackparrot_entry
.option pop
