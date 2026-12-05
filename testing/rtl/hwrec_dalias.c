/* HWREC D learning with page-aliased filter entries (BP r38c/r38d). Bare
 * metal, M mode. The D learning filters are indexed by line[13:0] ^
 * line[27:14] within a slot's region, so page A and the page 1 MiB above it
 * (2 MiB-aligned buffer) hash to the same 64 entries. Slot 0 learns over
 * four windows that touch both pages. A later replay must admit both pages
 * (~128 lines) and bring them near warm. Without a tag in the filter
 * entries, the page seen second looks already recorded and is never learned
 * (board r38c: ~10% of fresh learns lost one 4 KiB page, 54-66 misses).
 */
#include <stdint.h>
#include "bp_utils.h"

#define N 64
#define B_KIB 256
#define ALIAS_WORDS ((1 << 20) / 8)
static volatile uint64_t A[ALIAS_WORDS + N * 8] __attribute__((aligned(1 << 21)));
static volatile uint64_t B[B_KIB * 128] __attribute__((aligned(4096)));

#define CSRW(a, v) __asm__ volatile("csrw " #a ", %0" : : "r"((uint64_t)(v)) : "memory")
#define CSRR(a) ({ uint64_t _v; __asm__ volatile("csrr %0, " #a : "=r"(_v) : : "memory"); _v; })
static inline uint64_t cycles(void) { return CSRR(0xcc0); }
static void kv(char *k, uint64_t v) { bp_print_string(k); bp_hprint_uint64(v); bp_print_string(" "); }
static void spin(uint64_t n) { uint64_t t = cycles(); while (cycles() - t < n) ; }
static uint64_t sink;
static void evict(void) { uint64_t s = 0; for (unsigned i = 0; i < B_KIB * 128; i += 8) s += B[i]; sink += s; }
static uint64_t touch(void) {
  uint64_t s = 0, t0 = cycles();
  for (unsigned l = 0; l < N; ++l) s += A[l * 8];
  for (unsigned l = 0; l < N; ++l) s += A[ALIAS_WORDS + l * 8];
  uint64_t t = cycles() - t0; sink += s; return t;
}
static uint64_t admitted(void) { return (CSRR(0x9c3) >> 10) & 0xffff; }

int main(void) {
  for (unsigned i = 0; i < N * 8; ++i) { A[i] = i; A[ALIAS_WORDS + i] = ~i; }
  for (unsigned i = 0; i < B_KIB * 128; ++i) B[i] = i;
  evict();
  for (unsigned r = 0; r < 2; ++r) { CSRW(0x9c3, 0); spin(20000); CSRW(0x9c3, 1); spin(20000); }
  for (unsigned k = 0; k < 4; ++k) {
    evict();
    CSRW(0x9c3, 0); spin(20000);
    touch();
    CSRW(0x9c3, 1); spin(20000);
  }
  evict();
  uint64_t cold = touch();
  evict();
  uint64_t a0 = admitted();
  CSRW(0x9c3, 0); spin(150000);
  uint64_t adm = (admitted() - a0) & 0xffff;
  uint64_t rep = touch();
  uint64_t warm = touch();
  CSRW(0x9c3, 1);
  bp_print_string("DALIAS "); kv("admitted=", adm); kv("cold=", cold); kv("replayed=", rep);
  kv("warm=", warm); bp_print_string("\n");
  unsigned fail = 0;
  if (!(adm >= 2 * N - 8 && adm <= 2 * N + 8)) fail |= 1;   /* both pages */
  if (!(rep * 2 < cold)) fail |= 2;
  bp_print_string((sink == 0x1234) ? "x\n" : "");
  if (fail) { kv("DALIAS fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec_dalias\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec_dalias\n");
  bp_finish(0);
  return 0;
}
