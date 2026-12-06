/* Directed check of hardware-recorded replay footprints (BP_REPLAY_HWREC).
 * Bare metal, M mode; build the model with BP_REPLAY_HWREC_URUN=0 so I
 * triggers are eligible without a user-mode run.
 *
 * No table is programmed by software. D: slot 0 learns on its third trigger
 * from the demand misses of one cold touch of A, closed by a slot-1 trigger;
 * a later slot-0 trigger must then make the read of A near warm. I: the code
 * table learns on the third 0x5c0 trigger from one cold call of fg_code,
 * closed by the first 0x5c0 after two D triggers; a later 0x5c0 must make the
 * call near warm, and the table count must cover fg_code.
 */
#include <stdint.h>
#include "bp_utils.h"

#ifndef IPX_ENTRIES
#define IPX_ENTRIES 512   /* the model's BP_IPREFIX_ENTRIES */
#endif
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

/* BP r37 learns the I table over IWIN windows (1 + hwrec_i_append_lp) with
 * the table unpublished, keeping lines that miss in at least two of them. A
 * window opens on an eligible 0x5c0 and closes on the first 0x5c0 after two
 * D triggers. */
#ifndef IWIN
#define IWIN 4
#endif
#define LEARN_I(body) do { for (unsigned w_ = 0; w_ < IWIN; ++w_) {             \
    x += evict_code(60 + w_); CSRW(0x5c0, 0); body;                            \
    CSRW(0x9c3, 2); CSRW(0x9c3, 3); CSRW(0x5c0, 0); } } while (0)
int main(void) {
  uint64_t sink = 0;
  unsigned fail = 0;
  for (unsigned i = 0; i < A_LINES * 8; ++i) A[i] = i * 0x9e3779b97f4a7c15ULL;
  for (unsigned i = 0; i < B_KIB * 128; ++i) B[i] = i;

  /* ---- D ---- */
  sink += evict();
  uint64_t cold = touch(&sink), warm = touch(&sink);
  dtrig(0); dtrig(1); dtrig(0); dtrig(1);      /* two skipped triggers each */
  sink += evict();
  for (unsigned w = 0; w < 4; ++w) {           /* BP r38: four learning windows */
    if (w) sink += evict();
    CSRW(0x9c3, 0);                            /* slot 0's window opens */
    sink += touch(&sink);
    CSRW(0x9c3, 1);                            /* and closes */
  }
  uint64_t rd = 0;
  for (unsigned r = 0; r < 2; ++r) {
    sink += evict();
    CSRW(0x9c3, 0);
    spin(60000);
    rd = touch(&sink);
  }
  bp_print_string("HWREC_D "); kv("cold=", cold); kv("warm=", warm); kv("replayed=", rd);
  kv("status=", CSRR(0x9c3)); bp_print_string("\n");
  if (!(rd * 2 < cold)) fail |= 1;

  /* ---- I ---- */
  uint64_t x = 0;
  x += evict_code(1);
  for (unsigned k = 0; k < ILEARN; ++k) { CSRW(0x5c0, 0); spin(2000); }  /* skipped triggers */
  LEARN_I(x += fg_code(3));
  uint64_t st = CSRR(0x5c0);
  /* configured-count field: log2(IPX_ENTRIES)+1 bits from bit 4 (11 bits for 1024 entries) */
  unsigned cnt = (st >> 4) & (2 * IPX_ENTRIES - 1);
  x += evict_code(4);
  uint64_t t0 = cycles(); x += fg_code(5); uint64_t icold = cycles() - t0;
  x += evict_code(6);
  CSRW(0x5c0, 0);
  spin(100000);
  t0 = cycles(); x += fg_code(7); uint64_t irep = cycles() - t0;
  t0 = cycles(); x += fg_code(8); uint64_t iwarm = cycles() - t0;
  bp_print_string("HWREC_I "); kv("lines=", cnt); kv("cold=", icold); kv("warm=", iwarm);
  kv("replayed=", irep); kv("status=", CSRR(0x5c0)); bp_print_string("\n");
  if (cnt < FG_CODE_KIB * 16) fail |= 2;
  if (!(irep * 2 < icold)) fail |= 4;

  if ((sink ^ x) == 0x1234) bp_print_string("x\n");
  if (fail) { kv("HWREC fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec\n");
  bp_finish(0);
  return 0;
}
