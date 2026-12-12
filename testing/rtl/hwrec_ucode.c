/* Per-thread user-code ranges (BP_REPLAY_HWREC_UCODE). Bare metal: M mode
 * drives the triggers and drops to U mode (mret, MPP=0) to run user code,
 * which returns by ecall. Build the model with BP_REPLAY_HWREC,
 * BP_REPLAY_HWREC_UCODE and BP_IPREFIX_ENTRIES=1024.
 *  1. D slot 0's third trigger opens its user-code window; a cold U-mode run
 *     of ucode_a is recorded; a slot-1 trigger closes and publishes it.
 *  2. Slot 1 learns ucode_b the same way.
 *  3. After eviction, a slot-0 trigger must make ucode_a near warm, and must
 *     not bring in ucode_b (slot isolation); a slot-1 trigger brings ucode_b.
 *  4. A kernel-code trigger (CSR 0x5c0) during a user-code replay preempts
 *     it, and the user range is requeued (ucode_a still near warm).
 */
#include <stdint.h>
#include "bp_utils.h"

#define U_KIB 8
#define EVICT_CODE_KIB 48
#define D_KIB 256

#define STR_(x) #x
#define STR(x) STR_(x)
/* U-mode code: straight-line block, then ecall back to M mode. */
#define UCODE_BLOCK(name, kib, imm)                                             \
  __asm__(".pushsection .text\n.option push\n.option norvc\n.balign 64\n" #name ":\n"      \
          ".rept " STR(kib * 256 - 1) "\naddi t1, t1, " #imm "\n.endr\n"      \
          "ecall\n.option pop\n.popsection\n");                                             \
  extern char name[];
UCODE_BLOCK(ucode_a, U_KIB, 1)
UCODE_BLOCK(ucode_b, U_KIB, 2)
#define CODE_BLOCK(name, kib, imm)                                              \
  static uint64_t __attribute__((noinline, aligned(64))) name(uint64_t x) {    \
    __asm__ volatile(".option push\n.option norvc\n.rept " STR(kib * 256)      \
                     "\naddi %0, %0, " #imm "\n.endr\n.option pop" : "+r"(x)); \
    return x;                                                                   \
  }
CODE_BLOCK(evict_code, EVICT_CODE_KIB, 3)

/* run_user(fn): save callee-saved state, mret to fn in U mode; the ecall
 * traps to u_trap, which restores it and returns to the caller. */
uint64_t u_ctx;
__asm__(".pushsection .text\n.balign 4\n.globl run_user\nrun_user:\n"
        "addi sp, sp, -112\n sd ra, 0(sp)\n sd s0, 8(sp)\n sd s1, 16(sp)\n"
        "sd s2, 24(sp)\n sd s3, 32(sp)\n sd s4, 40(sp)\n sd s5, 48(sp)\n"
        "sd s6, 56(sp)\n sd s7, 64(sp)\n sd s8, 72(sp)\n sd s9, 80(sp)\n"
        "sd s10, 88(sp)\n sd s11, 96(sp)\n"
        "la t0, u_ctx\n sd sp, 0(t0)\n"
        "la t0, u_trap\n csrw mtvec, t0\n"
        "csrw mepc, a0\n li t0, 0x1800\n csrc mstatus, t0\n mret\n"
        ".balign 4\nu_trap:\n"
        "la t0, u_ctx\n ld sp, 0(t0)\n"
        "ld ra, 0(sp)\n ld s0, 8(sp)\n ld s1, 16(sp)\n ld s2, 24(sp)\n"
        "ld s3, 32(sp)\n ld s4, 40(sp)\n ld s5, 48(sp)\n ld s6, 56(sp)\n"
        "ld s7, 64(sp)\n ld s8, 72(sp)\n ld s9, 80(sp)\n ld s10, 88(sp)\n"
        "ld s11, 96(sp)\n addi sp, sp, 112\n ret\n.popsection\n");
void run_user(void *fn);

#define CSRW(a, v) __asm__ volatile("csrw " #a ", %0" : : "r"((uint64_t)(v)) : "memory")
#define CSRR(a) ({ uint64_t _v; __asm__ volatile("csrr %0, " #a : "=r"(_v) : : "memory"); _v; })
static inline uint64_t cycles(void) { return CSRR(0xcc0); }
static void kv(char *k, uint64_t v) { bp_print_string(k); bp_hprint_uint64(v); bp_print_string(" "); }
static void spin(uint64_t n) { uint64_t t = cycles(); while (cycles() - t < n) ; }
static volatile uint64_t B[D_KIB * 128] __attribute__((aligned(4096)));
static uint64_t x;
static void evict(void) {
  for (unsigned i = 0; i < D_KIB * 128; i += 8) x += B[i];
  x += evict_code(1); x += evict_code(2);
}
static void dtrig(unsigned slot) { CSRW(0x9c3, slot); spin(20000); }
static uint64_t tu(char *fn) { uint64_t t0 = cycles(); run_user(fn); return cycles() - t0; }

/* Bare-metal programs start in debug mode (the host's halt at load, dcsr.cause=3,
 * never dret'd); there every exception jumps to the debug exception PC without
 * setting mcause, so ecall cannot reach mtvec. Leave debug mode first (prv stays M). */
static void leave_debug(void) {
  __asm__ volatile("la t0, 1f\n csrw 0x7b1, t0\n dret\n1:\n" ::: "t0", "memory");
}
int main(void) {
  leave_debug();
  unsigned fail = 0;
  /* BP has no PMP: U mode can fetch anywhere with translation off. */
  run_user(ucode_a); run_user(ucode_b);          /* U mode works at all */
  uint64_t warm_a = tu(ucode_a);
  evict();
  uint64_t cold_a = tu(ucode_a);
  /* 1: slot 0 learns ucode_a (third trigger opens, slot 1 closes) */
  dtrig(0); dtrig(0); dtrig(0);
  evict(); CSRW(0x9c3, 0); run_user(ucode_a);    /* same-slot trigger restarts the window */
  dtrig(1);
  /* 2: slot 1 learns ucode_b */
  dtrig(1);
  evict(); CSRW(0x9c3, 1); run_user(ucode_b);
  dtrig(0);
  /* 3: replay per slot */
  evict(); dtrig(0);
  uint64_t rep_a = tu(ucode_a);
  uint64_t iso_b = tu(ucode_b);
  evict(); dtrig(1);
  uint64_t rep_b = tu(ucode_b);
  /* 4: a kernel-code trigger preempts the user replay, which is requeued */
  evict(); CSRW(0x9c3, 0); CSRW(0x5c0, 0); spin(20000);
  uint64_t pre_a = tu(ucode_a);
  uint64_t st = CSRR(0x5c0);
  bp_print_string("UCODE "); kv("warm_a=", warm_a); kv("cold_a=", cold_a); kv("rep_a=", rep_a);
  kv("iso_b=", iso_b); kv("rep_b=", rep_b); kv("pre_a=", pre_a); kv("ist=", st); bp_print_string("\n");
  if (!(cold_a > warm_a * 3)) fail |= 1;          /* eviction works */
  if (!(rep_a * 2 < cold_a)) fail |= 2;
  if (!(iso_b * 4 > cold_a * 3)) fail |= 4;       /* slot 0 did not replay ucode_b */
  if (!(rep_b * 2 < cold_a)) fail |= 8;
  if (!(pre_a * 2 < cold_a)) fail |= 16;
  if (x == 0x1234) bp_print_string("x\n");
  if (fail) { kv("UCODE fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec_ucode\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec_ucode\n");
  bp_finish(0);
  return 0;
}
