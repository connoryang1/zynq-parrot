/* Append learning of the hardware-recorded I footprint (BP_REPLAY_HWREC).
 * Bare metal, M mode; build the model with BP_REPLAY_HWREC_URUN=0.
 * The first learning window runs only code_a, so the table misses code_b.
 * The next eligible 0x5c0 trigger replays code_a and opens an append window
 * that runs code_a + code_b: only the residual misses (code_b) are appended.
 * The append window starts running code right after the trigger, so demand
 * misses race the replay of code_a: they must not be appended again (presence
 * filter). Further windows must leave the count unchanged (no relearn loop,
 * board-r33). A later replay must then make code_a + code_b near warm, and
 * the table count must cover both blocks without re-recording code_a.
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
  CSRW(0x5c0, 0);                        /* first window opens */
  x += code_a(3);
  close_window();
  unsigned c1 = count();
  x += evict_code(4);
  uint64_t t0 = cycles(); x += code_a(5); x += code_b(5); uint64_t cold = cycles() - t0;
  x += evict_code(6);
  CSRW(0x5c0, 0);                        /* replays code_a; append window opens */
  x += code_a(7); x += code_b(7);        /* races the replay of code_a */
  close_window();
  unsigned c2 = count();
  for (unsigned k = 0; k < 4; ++k) {     /* 2nd append window records code_b; then stable */
    x += evict_code(20 + k);
    CSRW(0x5c0, 0);
    x += code_a(30 + k); x += code_b(30 + k);
    close_window();
  }
  unsigned c3 = count();
  x += evict_code(8);
  CSRW(0x5c0, 0);                        /* replay (second append window, left open) */
  spin(150000);
  t0 = cycles(); x += code_a(9); x += code_b(9); uint64_t rep = cycles() - t0;
  t0 = cycles(); x += code_a(10); x += code_b(10); uint64_t warm = cycles() - t0;
  bp_print_string("IAPP "); kv("first=", c1); kv("appended=", c2); kv("later=", c3); kv("cold=", cold);
  kv("replayed=", rep); kv("warm=", warm); bp_print_string("\n");
  if (c1 < BLK_KIB * 16 || c1 > BLK_KIB * 16 + 24) fail |= 1;          /* code_a only */
  if (c2 > c1 + 8) fail |= 2;                       /* two-hit: first sighting only marks */
  if (!(rep * 2 < cold)) fail |= 4;
  if (c3 < c1 + BLK_KIB * 16 || c3 > c1 + BLK_KIB * 16 + 24) fail |= 8; /* + code_b on 2nd hit, then stable */
  bp_print_string(x == 0x1234 ? "x\n" : "");
  if (fail) { kv("IAPP fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec_iapp\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec_iapp\n");
  bp_finish(0);
  return 0;
}
