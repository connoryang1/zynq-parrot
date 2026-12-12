/* FP data-movement check (bare metal, M mode). With BP_NO_FPU the FP register
 * file can hold raw IEEE bits instead of the HardFloat recoding, so every FP
 * instruction that still has a datapath must stay bit-exact: fld/fsd, flw/fsw,
 * fmv.x.d/fmv.d.x, fmv.x.w/fmv.w.x, fsgnj/fsgnjn/fsgnjx (.d and .s, which
 * include fmv.d/fneg/fabs), NaN-boxing of single values, and a 32-register
 * save/restore as the Linux context switch does (__fstate_save/restore).
 * Patterns cover zero, -0, denormals, normals, inf, quiet and signaling NaNs,
 * and non-NaN-boxed upper halves. Expected values follow the RISC-V spec.
 */
#include <stdint.h>
#include "bp_utils.h"

/* Patterns are stored XOR K: the simulation memory loader skips all-zero
 * words (memory is assumed zeroed), so a literal 0 in read-only data reads
 * as garbage. */
#define K 0x5a5a5a5a5a5a5a5aULL
static const uint64_t patk[] = {
  0x5a5a5a5a5a5a5a5aULL, 0xda5a5a5a5a5a5a5aULL, 0x5a5a5a5a5a5a5a5bULL, 0xda55a5a5a5a5a5a5ULL,
  0x65aa5a5a5a5a5a5aULL, 0x9a537ba10e1e7742ULL, 0x25aa5a5a5a5a5a5aULL, 0xa5aa5a5a5a5a5a5aULL,
  0x25a25a5a5a5a5a5aULL, 0x25aa5a5a5a5a5a5bULL, 0xa5ae5a5a5a5a5b79ULL, 0x486e0c22c0e684aaULL,
  0xa5a5a5a565da5a5aULL, 0xa5a5a5a5da5a5a5bULL, 0xa5a5a5a5259a5a5aULL, 0xa5a5a5a525da5a5bULL,
  0xa5a5a5a465da5a5aULL, 0x5a5a5a5aa5a5a5a5ULL, 0xa5a5a5a5a5a5a5a5ULL, 0x0f0ff0f05a5aa5a5ULL,
};
#define NP (sizeof(patk) / sizeof(patk[0]))
static uint64_t pat(unsigned i) { return *(volatile const uint64_t *)&patk[i] ^ K; }
static volatile uint64_t mem[NP], out[64];
static unsigned fails;

static void check(unsigned code, unsigned i, uint64_t got, uint64_t exp) {
  if (got == exp) return;
  ++fails;
  bp_print_string("[FPMOVE] mismatch code "); bp_hprint_uint64(code);
  bp_print_string(" i "); bp_hprint_uint64(i);
  bp_print_string(" got "); bp_hprint_uint64(got);
  bp_print_string(" exp "); bp_hprint_uint64(exp); bp_print_string("\n");
}
static uint64_t box(uint32_t w) { return 0xffffffff00000000ULL | w; }
static uint64_t sext(uint32_t w) { return (uint64_t)(int64_t)(int32_t)w; }
/* Single value as an fsgnj.s operand: not NaN-boxed reads as the canonical NaN. */
static uint32_t sval(uint64_t r) { return (r >> 32) == 0xffffffffu ? (uint32_t)r : 0x7fc00000u; }

int main(void) {
  for (unsigned i = 0; i < NP; ++i) mem[i] = pat(i);
  for (unsigned i = 0; i < NP; ++i) {
    uint64_t p = pat(i), a = pat((i + 7) % NP), r;
    uint32_t w = (uint32_t)p;
    check(0, i, mem[i], p);  /* integer view of the source word */
    /* 1 fld/fsd round trip */
    __asm__ volatile("fld ft0, 0(%1)\n fsd ft0, 0(%0)" : : "r"(&out[0]), "r"(&mem[i]) : "ft0", "memory");
    check(1, i, out[0], p);
    /* 2 fmv.d.x / fmv.x.d */
    __asm__ volatile("fmv.d.x ft1, %1\n fmv.x.d %0, ft1" : "=r"(r) : "r"(p) : "ft1");
    check(2, i, r, p);
    /* 3 flw then fsd: NaN-boxed */
    __asm__ volatile("flw ft2, 0(%1)\n fsd ft2, 0(%0)" : : "r"(&out[1]), "r"(&mem[i]) : "ft2", "memory");
    check(3, i, out[1], box(w));
    /* 4 flw then fsw: low word back */
    out[2] = 0x1111111111111111ULL;
    __asm__ volatile("flw ft3, 0(%1)\n fsw ft3, 0(%0)" : : "r"(&out[2]), "r"(&mem[i]) : "ft3", "memory");
    check(4, i, out[2], 0x1111111100000000ULL | w);
    /* 5 fmv.w.x then fmv.x.w (sign-extended) and fmv.x.d (boxed) */
    uint64_t r2;
    __asm__ volatile("fmv.w.x ft4, %2\n fmv.x.w %0, ft4\n fmv.x.d %1, ft4" : "=r"(r), "=r"(r2) : "r"(p) : "ft4");
    check(5, i, r, sext(w)); check(6, i, r2, box(w));
    /* 7 fld then fmv.x.w: low word of a double register */
    __asm__ volatile("fld ft5, 0(%1)\n fmv.x.w %0, ft5" : "=r"(r) : "r"(&mem[i]) : "ft5");
    check(7, i, r, sext(w));
    /* 8 fsgnj.d family on doubles */
    uint64_t sj, sn, sx;
    __asm__ volatile("fmv.d.x ft6, %3\n fmv.d.x ft7, %4\n"
                     "fsgnj.d fa0, ft6, ft7\n fmv.x.d %0, fa0\n"
                     "fsgnjn.d fa1, ft6, ft7\n fmv.x.d %1, fa1\n"
                     "fsgnjx.d fa2, ft6, ft7\n fmv.x.d %2, fa2"
                     : "=r"(sj), "=r"(sn), "=r"(sx) : "r"(p), "r"(a) : "ft6", "ft7", "fa0", "fa1", "fa2");
    uint64_t m = 0x7fffffffffffffffULL, sb = 1ULL << 63;
    check(8, i, sj, (p & m) | (a & sb));
    check(9, i, sn, (p & m) | (~a & sb));
    check(10, i, sx, p ^ (a & sb));
    /* 11 fsgnj.s family (operands via fmv.d.x: boxing as in pat) */
    __asm__ volatile("fmv.d.x ft8, %3\n fmv.d.x ft9, %4\n"
                     "fsgnj.s fa3, ft8, ft9\n fmv.x.d %0, fa3\n"
                     "fsgnjn.s fa4, ft8, ft9\n fmv.x.d %1, fa4\n"
                     "fsgnjx.s fa5, ft8, ft9\n fmv.x.d %2, fa5"
                     : "=r"(sj), "=r"(sn), "=r"(sx) : "r"(p), "r"(a) : "ft8", "ft9", "fa3", "fa4", "fa5");
    uint32_t x = sval(p), y = sval(a), wm = 0x7fffffffu, wb = 1u << 31;
    check(11, i, sj, box((x & wm) | (y & wb)));
    check(12, i, sn, box((x & wm) | (~y & wb)));
    check(13, i, sx, box(x ^ (y & wb)));
  }
  /* 14 save/restore all 32 registers through memory, as the kernel does */
  static volatile uint64_t save[32];
  for (unsigned k = 0; k < 32; ++k) save[k] = pat(k % NP) ^ (k * 0x0101010101010101ULL);
#define LD(n) "fld f" #n ", " #n "*8(%0)\n"
#define SD(n) "fsd f" #n ", " #n "*8(%0)\n"
#define ALL(M) M(0) M(1) M(2) M(3) M(4) M(5) M(6) M(7) M(8) M(9) M(10) M(11) M(12) M(13) M(14) M(15) \
               M(16) M(17) M(18) M(19) M(20) M(21) M(22) M(23) M(24) M(25) M(26) M(27) M(28) M(29) M(30) M(31)
  __asm__ volatile(ALL(LD) : : "r"(save) : "memory");
  __asm__ volatile(ALL(SD) : : "r"(out) : "memory");
  for (unsigned k = 0; k < 32; ++k) check(14, k, out[k], save[k]);
  if (fails) { bp_print_string("[BSG-FAIL] fp move\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] fp move\n");
  bp_finish(0);
}
