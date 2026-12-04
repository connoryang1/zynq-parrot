/* Noise robustness of HWREC I append learning (two-hit rule, BP r36).
 * Bare metal, M mode; build the model with BP_REPLAY_HWREC_URUN=0.
 * The first window learns code_a. The three append windows each run code_a,
 * the repeating code_b, and a different one-off block (noise_0..2). Only
 * code_b repeats across append windows, so the final table must be code_a +
 * code_b: no noise lines (each seen once), and code_b recorded on its second
 * sighting. Without the two-hit rule (r34) the table would also take the
 * three noise blocks.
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
  unsigned fail = 0;
  x += evict_code(1);
  for (unsigned k = 0; k < ILEARN; ++k) { CSRW(0x5c0, 0); spin(2000); }
  x += evict_code(2);
  CSRW(0x5c0, 0);                        /* first window: code_a */
  x += code_a(3);
  close_window();
  unsigned c1 = count();
  unsigned c[3];
  for (unsigned k = 0; k < 3; ++k) {     /* the three append windows */
    x += evict_code(20 + k);
    CSRW(0x5c0, 0);
    x += code_a(30 + k); x += code_b(30 + k);
    if (k == 0) x += noise_0(40); else if (k == 1) x += noise_1(41); else x += noise_2(42);
    close_window();
    c[k] = count();
  }
  bp_print_string("INOISE "); kv("first=", c1); kv("w0=", c[0]); kv("w1=", c[1]); kv("w2=", c[2]);
  bp_print_string("\n");
  if (c1 < BLK_KIB * 16 || c1 > BLK_KIB * 16 + 24) fail |= 1;                     /* code_a only */
  if (c[0] > c1 + 8) fail |= 2;                                                     /* first sighting marks only */
  if (c[1] < c1 + BLK_KIB * 16 || c[1] > c1 + BLK_KIB * 16 + 24) fail |= 4;         /* + code_b, no noise_1 */
  if (c[2] > c[1] + 8) fail |= 8;                                                   /* noise_2 not added */
  bp_print_string(x == 0x1234 ? "x\n" : "");
  if (fail) { kv("INOISE fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec_inoise\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec_inoise\n");
  bp_finish(0);
  return 0;
}
