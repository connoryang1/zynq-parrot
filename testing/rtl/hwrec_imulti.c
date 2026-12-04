/* Silent multi-window HWREC I learning (BP r37). Bare metal, M mode; build
 * the model with BP_REPLAY_HWREC_URUN=0. Four learning windows: code_a runs
 * in all four, code_b in windows 1 and 3, code_c in window 2 only, and a
 * different noise block in each. The table must stay unpublished (count 0,
 * no replay) until the fourth window closes, then hold exactly the lines that
 * missed in at least two windows: code_a + code_b, not code_c or noise.
 * A later trigger must then bring code_a + code_b near warm.
 */
#include <stdint.h>
#include "bp_utils.h"

#ifndef ILEARN
#define ILEARN 2   /* skipped I triggers before learning: the model's BP_REPLAY_HWREC_ILEARN */
#endif
#define BLK_KIB 4
#define EVICT_CODE_KIB 48

#define STR_(x) #x
#define STR(x) STR_(x)
#define CODE_BLOCK(name, kib, imm)                                              \
  static uint64_t __attribute__((noinline, aligned(64))) name(uint64_t x) {    \
    __asm__ volatile(".option push\n.option norvc\n.rept " STR(kib * 256)      \
                     "\naddi %0, %0, " #imm "\n.endr\n.option pop" : "+r"(x)); \
    return x;                                                                   \
  }
CODE_BLOCK(code_a, BLK_KIB, 1)
CODE_BLOCK(code_b, BLK_KIB, 2)
CODE_BLOCK(noise_0, BLK_KIB, 4)
CODE_BLOCK(noise_1, BLK_KIB, 5)
CODE_BLOCK(noise_2, BLK_KIB, 6)
CODE_BLOCK(noise_3, BLK_KIB, 7)
CODE_BLOCK(code_c, BLK_KIB, 8)
CODE_BLOCK(evict_code, EVICT_CODE_KIB, 3)

#define CSRW(a, v) __asm__ volatile("csrw " #a ", %0" : : "r"((uint64_t)(v)) : "memory")
#define CSRR(a) ({ uint64_t _v; __asm__ volatile("csrr %0, " #a : "=r"(_v) : : "memory"); _v; })
static inline uint64_t cycles(void) { return CSRR(0xcc0); }
static void kv(char *k, uint64_t v) { bp_print_string(k); bp_hprint_uint64(v); bp_print_string(" "); }
static void spin(uint64_t n) { uint64_t t = cycles(); while (cycles() - t < n) ; }
static unsigned count(void) { return (CSRR(0x5c0) >> 4) & 0x3ff; }
static void close_window(void) { CSRW(0x9c3, 2); CSRW(0x9c3, 3); CSRW(0x5c0, 0); spin(100000); }

int main(void) {
  uint64_t x = 0;
  unsigned fail = 0, c[4];
  x += evict_code(1);
  for (unsigned k = 0; k < ILEARN; ++k) { CSRW(0x5c0, 0); spin(2000); }
  for (unsigned k = 0; k < 4; ++k) {
    x += evict_code(20 + k);
    CSRW(0x5c0, 0);
    x += code_a(30 + k);
    if (k & 1) x += code_b(30 + k);
    if (k == 2) x += code_c(30 + k);
    if (k == 0) x += noise_0(40); else if (k == 1) x += noise_1(41);
    else if (k == 2) x += noise_2(42); else x += noise_3(43);
    close_window();
    c[k] = count();
  }
  x += evict_code(50);
  uint64_t t0 = cycles(); x += code_a(51); x += code_b(51); uint64_t cold = cycles() - t0;
  x += evict_code(52);
  CSRW(0x5c0, 0); spin(20000);
  t0 = cycles(); x += code_a(53); x += code_b(53); uint64_t rep = cycles() - t0;
  t0 = cycles(); x += code_a(54); x += code_b(54); uint64_t warm = cycles() - t0;
  bp_print_string("IMULTI "); kv("w0=", c[0]); kv("w1=", c[1]); kv("w2=", c[2]); kv("w3=", c[3]);
  kv("cold=", cold); kv("replayed=", rep); kv("warm=", warm); bp_print_string("\n");
  if (c[0] | c[1] | c[2]) fail |= 1;                                        /* unpublished while learning */
  if (c[3] < 2 * BLK_KIB * 16 || c[3] > 2 * BLK_KIB * 16 + 24) fail |= 2;   /* code_a + code_b only */
  if (!(rep * 2 < cold)) fail |= 4;
  bp_print_string(x == 0x1234 ? "x\n" : "");
  if (fail) { kv("IMULTI fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec_imulti\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec_imulti\n");
  bp_finish(0);
  return 0;
}
