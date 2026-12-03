/* Only the explicit 0x5c0 trigger may open I learning (BP_REPLAY_HWREC).
 * Derived from hwrec_iovf.c: every skipped I trigger is followed by a D
 * trigger (whose chained follow trigger also reaches the I table, as in
 * try_to_wake_up() on Linux), and the learning trigger is followed by a
 * D trigger too. The table must still learn exactly fg_code's window, not
 * a window opened at a follow trigger.
 */
#include <stdint.h>
#include "bp_utils.h"

#ifndef ILEARN
#define ILEARN 2   /* skipped I triggers before learning: the model's BP_REPLAY_HWREC_ILEARN */
#endif
#define A_LINES 128
#define B_KIB 256
#define FG_CODE_KIB 8
#define EVICT_CODE_KIB 48
static volatile uint64_t A[A_LINES * 8] __attribute__((aligned(4096)));
static volatile uint64_t B[B_KIB * 128] __attribute__((aligned(4096)));

#define STR_(x) #x
#define STR(x) STR_(x)
#define CODE_BLOCK(name, kib, imm)                                              \
  static uint64_t __attribute__((noinline, aligned(64))) name(uint64_t x) {    \
    __asm__ volatile(".option push\n.option norvc\n.rept " STR(kib * 256)      \
                     "\naddi %0, %0, " #imm "\n.endr\n.option pop" : "+r"(x)); \
    return x;                                                                   \
  }
CODE_BLOCK(fg_code, FG_CODE_KIB, 1)
CODE_BLOCK(evict_code, EVICT_CODE_KIB, 3)

#define CSRW(a, v) __asm__ volatile("csrw " #a ", %0" : : "r"((uint64_t)(v)) : "memory")
#define CSRR(a) ({ uint64_t _v; __asm__ volatile("csrr %0, " #a : "=r"(_v) : : "memory"); _v; })
static inline uint64_t cycles(void) { return CSRR(0xcc0); }
static void kv(char *k, uint64_t v) { bp_print_string(k); bp_hprint_uint64(v); bp_print_string(" "); }
static void spin(uint64_t n) { uint64_t t = cycles(); while (cycles() - t < n) ; }

static uint64_t evict(void) {
  uint64_t s = 0;
  for (unsigned i = 0; i < B_KIB * 128; i += 8) s += B[i];
  return s;
}
static uint64_t touch(uint64_t *sum) {
  uint64_t s = 0, t0 = cycles();
  for (unsigned l = 0; l < A_LINES; ++l) s += A[l * 8];
  uint64_t t = cycles() - t0;
  *sum += s;
  return t;
}
static void dtrig(unsigned slot) { CSRW(0x9c3, slot); spin(20000); }

int main(void) {
  uint64_t sink = 0;
  (void)touch; (void)dtrig;
  unsigned fail = 0;
  for (unsigned i = 0; i < A_LINES * 8; ++i) A[i] = i * 0x9e3779b97f4a7c15ULL;
  for (unsigned i = 0; i < B_KIB * 128; ++i) B[i] = i;

  /* ---- I ---- */
  uint64_t x = 0;
  x += evict_code(1);
  for (unsigned k = 0; k < ILEARN; ++k) { CSRW(0x5c0, 0); spin(2000); CSRW(0x9c3, 2); spin(2000); }  /* skipped, each with a follow */
  x += evict_code(2);
  CSRW(0x5c0, 0);                              /* learn window opens */
  unsigned ovf = 0;
  x += fg_code(3);
  CSRW(0x9c3, 2); CSRW(0x9c3, 3);              /* two D triggers */
  CSRW(0x5c0, 0);                              /* closes the code window */
  uint64_t st = CSRR(0x5c0);
  unsigned cnt = (st >> 4) & 0x3ff;
  x += evict_code(4);
  uint64_t t0 = cycles(); x += fg_code(5); uint64_t icold = cycles() - t0;
  x += evict_code(6);
  CSRW(0x5c0, 0);
  spin(100000);
  t0 = cycles(); x += fg_code(7); uint64_t irep = cycles() - t0;
  t0 = cycles(); x += fg_code(8); uint64_t iwarm = cycles() - t0;
  bp_print_string("HWREC_I "); kv("ovf=", ovf); kv("lines=", cnt); kv("cold=", icold); kv("warm=", iwarm);
  kv("replayed=", irep); kv("status=", CSRR(0x5c0)); bp_print_string("\n");
  if (ovf != 0) fail |= 8;
  if (cnt < FG_CODE_KIB * 16 || cnt > 2 * FG_CODE_KIB * 16) fail |= 2;
  if (!(irep * 2 < icold)) fail |= 4;

  bp_print_string((sink ^ x) == 0x1234 ? "x\n" : "");
  if (fail) { kv("HWREC fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec_ifollow\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec_ifollow\n");
  bp_finish(0);
  return 0;
}
