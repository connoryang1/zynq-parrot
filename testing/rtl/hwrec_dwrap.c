/* HWREC D relearning across filter-epoch wrap (BP r38e). Bare metal, M mode.
 * Each D slot's learning filters tag entries with a 2-bit epoch that
 * advances on every learn (1, 2, 3, 1, ...) and are never cleared, so the
 * fourth learn of a slot reuses the first learn's epoch. Slot 0 learns pages
 * P0, P1, P2, P0, P1 (as a freshly forked Linux task may get a physical page
 * the slot recorded three learns earlier; relearning the same page every
 * time hides the bug, since its sets get rewritten each learn). Every learn
 * must admit its page and replay it near warm; with stale entries matching,
 * the fourth learn sees P0 as already recorded and admits nothing (board
 * r38c/r38e: one page lost in the first replay cell of a case).
 */
#include <stdint.h>
#include "bp_utils.h"

#define N 64
#define LEARNS 5
#define B_KIB 256
static volatile uint64_t A[3 * N * 8] __attribute__((aligned(4096)));
static volatile uint64_t B[B_KIB * 128] __attribute__((aligned(4096)));

#define CSRW(a, v) __asm__ volatile("csrw " #a ", %0" : : "r"((uint64_t)(v)) : "memory")
#define CSRR(a) ({ uint64_t _v; __asm__ volatile("csrr %0, " #a : "=r"(_v) : : "memory"); _v; })
static inline uint64_t cycles(void) { return CSRR(0xcc0); }
static void kv(char *k, uint64_t v) { bp_print_string(k); bp_hprint_uint64(v); bp_print_string(" "); }
static void spin(uint64_t n) { uint64_t t = cycles(); while (cycles() - t < n) ; }
static uint64_t sink;
static void evict(void) { uint64_t s = 0; for (unsigned i = 0; i < B_KIB * 128; i += 8) s += B[i]; sink += s; }
static unsigned pg;
static uint64_t touch(void) {
  uint64_t s = 0, t0 = cycles();
  for (unsigned l = 0; l < N; ++l) s += A[pg * N * 8 + l * 8];
  uint64_t t = cycles() - t0; sink += s; return t;
}
static uint64_t admitted(void) { return (CSRR(0x9c3) >> 10) & 0xffff; }

int main(void) {
  for (unsigned i = 0; i < 3 * N * 8; ++i) A[i] = i;
  for (unsigned i = 0; i < B_KIB * 128; ++i) B[i] = i;
  unsigned fail = 0;
  uint64_t cold = 0;
  for (unsigned k = 0; k < LEARNS; ++k) {
    pg = k % 3;
    CSRW(0x9c2, 0); CSRW(0x9c2, 1);             /* relearn slots 0 and 1 */
    for (unsigned r = 0; r < 2; ++r) { CSRW(0x9c3, 0); spin(20000); CSRW(0x9c3, 1); spin(20000); }
    for (unsigned w = 0; w < 4; ++w) {
      evict();
      CSRW(0x9c3, 0); spin(20000);
      touch();
      CSRW(0x9c3, 1); spin(20000);
    }
    evict();
    if (k == 0) { cold = touch(); evict(); }
    uint64_t a0 = admitted();
    CSRW(0x9c3, 0); spin(150000);
    uint64_t adm = (admitted() - a0) & 0xffff;
    uint64_t rep = touch();
    CSRW(0x9c3, 1); spin(20000);
    bp_print_string("DWRAP "); kv("learn=", k); kv("admitted=", adm); kv("cold=", cold); kv("replayed=", rep);
    bp_print_string("\n");
    if (!(adm >= N - 4 && adm <= N + 8)) fail |= 1u << (2 * k);
    if (!(rep * 2 < cold)) fail |= 2u << (2 * k);
  }
  if (sink == 0x1234) bp_print_string("x\n");
  if (fail) { kv("DWRAP fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec_dwrap\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec_dwrap\n");
  bp_finish(0);
  return 0;
}
