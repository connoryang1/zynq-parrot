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
    li t0, 3
    bne a2, t0, 1f
    bnez a3, 1f
.Ldispatch:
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
.balign 64
.global prpc_blackparrot_callback_entry
.type prpc_blackparrot_callback_entry, @function
prpc_blackparrot_callback_entry:
    li t0, 4
    bne a5, t0, 1b
    li t0, 3
    bne a2, t0, 1b
    bnez a3, 1b
    lla t1, prpc_suspended_frame
    ld t0, 0(t1)
    beqz t0, .Ldispatch
/* The descriptor installs the original stack top on every entry. Resume
 * before any pushes so that the suspended C frames remain intact. Only a
 * private word can select a continuation; no shared pointers become SP/PC. */
    ld t2, 104(t0)
    bne a0, t2, 1b
    ld t2, 112(t0)
    bne a1, t2, 1b
    sd zero, 0(t1)
    mv sp, t0
    ld ra, 0(sp)
    ld s0, 8(sp)
    ld s1, 16(sp)
    ld s2, 24(sp)
    ld s3, 32(sp)
    ld s4, 40(sp)
    ld s5, 48(sp)
    ld s6, 56(sp)
    ld s7, 64(sp)
    ld s8, 72(sp)
    ld s9, 80(sp)
    ld s10, 88(sp)
    ld s11, 96(sp)
    addi sp, sp, 128
    li a0, 0
    ret

.size prpc_blackparrot_callback_entry, .-prpc_blackparrot_callback_entry

.global prpc_blackparrot_yield
.type prpc_blackparrot_yield, @function
prpc_blackparrot_yield:
    addi sp, sp, -128
    sd ra, 0(sp)
    sd s0, 8(sp)
    sd s1, 16(sp)
    sd s2, 24(sp)
    sd s3, 32(sp)
    sd s4, 40(sp)
    sd s5, 48(sp)
    sd s6, 56(sp)
    sd s7, 64(sp)
    sd s8, 72(sp)
    sd s9, 80(sp)
    sd s10, 88(sp)
    sd s11, 96(sp)
    sd a1, 104(sp)
    sd a2, 112(sp)
    lla t1, prpc_suspended_frame
    sd sp, 0(t1)
    j 2b
.size prpc_blackparrot_yield, .-prpc_blackparrot_yield
.section .bss.prpc_suspended_frame,"aw",@nobits
.balign 8
prpc_suspended_frame:
    .zero 8
.option pop
