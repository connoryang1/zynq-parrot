/* Per-slot learning cap of hardware-recorded D footprints (BP_REPLAY_HWREC).
 * Slot 0 gets a 64-line cap (CSR 0x9c2 with bit 62), slot 1 none. Each
 * learns from a turn that touches its 64-line array and then scans a
 * 256 KiB buffer. A replay of slot 0 must then admit ~64 lines below L1
 * (status bits 25:10) and slot 1 the full 256, and both arrays must read
 * near warm after their replay.
 */
#include <stdint.h>
#include "bp_utils.h"

#define N 64
#define B_KIB 256
#ifndef DWIN
#define DWIN 4
#endif
static volatile uint64_t W[2][N * 8] __attribute__((aligned(4096)));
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
  uint64_t t = cycles() - t0; sink += s; return t;
}
static uint64_t admitted(void) { return (CSRR(0x9c3) >> 10) & 0xffff; }

int main(void) {
  uint64_t cold[2], rep[2], adm[2];
  for (unsigned w = 0; w < 2; ++w) for (unsigned i = 0; i < N * 8; ++i) W[w][i] = i + w;
  for (unsigned i = 0; i < B_KIB * 128; ++i) B[i] = i;
  /* cap: slot 0 -> 64 lines (count field bits 7:2 and 36:32) */
  CSRW(0x9c2, (1ULL << 62) | ((uint64_t)(N & 63) << 2) | ((uint64_t)(N >> 6) << 32) | 0);
  evict();
  /* the third trigger of each slot opens learning; BP r38 learns over DWIN
   * of the slot's windows before publishing */
  for (unsigned r = 0; r < 2 + DWIN; ++r)
    for (unsigned s = 0; s < 2; ++s) {
      CSRW(0x9c3, s); spin(20000);
      uint64_t t = touch(s);
      if (r == 0) cold[s] = t;
      evict();
    }
  for (unsigned s = 0; s < 2; ++s) {
    evict();
    uint64_t a0 = admitted();
    CSRW(0x9c3, s); spin(150000);
    adm[s] = (admitted() - a0) & 0xffff;
    rep[s] = touch(s);
  }
  CSRW(0x9c3, 0);                            /* close slot 1's window if open */
  for (unsigned s = 0; s < 2; ++s) {
    bp_print_string("CAP "); kv("slot=", s); kv("cold=", cold[s]); kv("replayed=", rep[s]);
    kv("admitted=", adm[s]); bp_print_string("\n");
  }
  unsigned fail = 0;
  if (!(adm[0] >= N - 8 && adm[0] <= N + 8)) fail |= 1;
  if (!(adm[1] > 200)) fail |= 2;
  for (unsigned s = 0; s < 2; ++s) if (!(rep[s] * 2 < cold[s])) fail |= 4 << s;
  bp_print_string((sink == 0x1234) ? "x\n" : "");
  if (fail) { kv("CAP fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec_cap\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec_cap\n");
  bp_finish(0);
  return 0;
}
