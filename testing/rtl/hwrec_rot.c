/* Hardware-recorded D footprints (BP_REPLAY_HWREC) under the Linux ping-pong
 * slot rotation: each round fires slots 0 (fg switch-in), 2 (fg wake),
 * 1 (bg switch-in), 3 (bg wake), each followed by touching that window's own
 * 64-line array; the user windows (0, 1) also scan a 256 KiB thrash buffer,
 * so their recordings fill with junk, as on the board. Every slot learns on
 * its third trigger (round 2); from round 3 each window's touch should run
 * near warm. Prints per-round touch cycles of the four windows.
 */
#include <stdint.h>
#include "bp_utils.h"

#define N 64
#define B_KIB 256
#define ROUNDS 8   /* BP r38: slots learn over rounds 2..5 (DWIN = 4 windows) */
static volatile uint64_t W[4][N * 8] __attribute__((aligned(4096)));
static volatile uint64_t B[B_KIB * 128] __attribute__((aligned(4096)));

#define CSRW(a, v) __asm__ volatile("csrw " #a ", %0" : : "r"((uint64_t)(v)) : "memory")
#define CSRR(a) ({ uint64_t _v; __asm__ volatile("csrr %0, " #a : "=r"(_v) : : "memory"); _v; })
static inline uint64_t cycles(void) { return CSRR(0xcc0); }
static void kv(char *k, uint64_t v) { bp_print_string(k); bp_hprint_uint64(v); bp_print_string(" "); }
static void spin(uint64_t n) { uint64_t t = cycles(); while (cycles() - t < n) ; }

static uint64_t sink;
static void evict(void) { uint64_t s = 0; for (unsigned i = 0; i < B_KIB * 128; i += 8) s += B[i]; sink += s; }
static uint64_t touch(unsigned w) {
  uint64_t s = 0, t0 = cycles();
  for (unsigned l = 0; l < N; ++l) s += W[w][l * 8];
  uint64_t t = cycles() - t0;
  sink += s;
  return t;
}

int main(void) {
  static const unsigned order[4] = {0, 2, 1, 3};
  uint64_t t[ROUNDS][4];
  for (unsigned w = 0; w < 4; ++w) for (unsigned i = 0; i < N * 8; ++i) W[w][i] = i + w;
  for (unsigned i = 0; i < B_KIB * 128; ++i) B[i] = i;
  evict();
  for (unsigned r = 0; r < ROUNDS; ++r)
    for (unsigned k = 0; k < 4; ++k) {
      unsigned s = order[k];
      CSRW(0x9c3, s);
      spin(30000);
      t[r][s] = touch(s);
      if (s < 2) evict();            /* user turn: thrash after the work */
      else { evict(); }              /* other context's thrash before its wake */
    }
  unsigned fail = 0;
  for (unsigned r = 0; r < ROUNDS; ++r) {
    bp_print_string("ROT "); kv("r=", r);
    for (unsigned s = 0; s < 4; ++s) kv("t=", t[r][s]);
    bp_print_string("\n");
  }
  for (unsigned s = 0; s < 4; ++s)
    if (!(t[ROUNDS - 1][s] * 2 < t[0][s])) fail |= 1u << s;
  kv("status=", CSRR(0x9c3)); bp_print_string("\n");
  bp_print_string((sink == 0x1234) ? "x\n" : "");
  if (fail) { kv("ROT fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec_rot\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec_rot\n");
  bp_finish(0);
  return 0;
}
