/* Silent multi-window HWREC D learning (BP r38). Bare metal, M mode. Slot 0
 * learns over four of its windows (opened by a slot-0 trigger, closed by a
 * slot-1 trigger) with its count unpublished: W[0] is touched in every
 * window, W[1] in windows 1 and 3, W[2] in window 2 only, and a different
 * W[3+k] in each. A later slot-0 replay must admit only W[0] + W[1]
 * (~128 lines), bring both near warm, and leave W[2] cold.
 */
#include <stdint.h>
#include "bp_utils.h"

#define N 64
#define B_KIB 256
static volatile uint64_t W[7][N * 8] __attribute__((aligned(4096)));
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
  for (unsigned w = 0; w < 7; ++w) for (unsigned i = 0; i < N * 8; ++i) W[w][i] = i + w;
  for (unsigned i = 0; i < B_KIB * 128; ++i) B[i] = i;
  evict();
  for (unsigned r = 0; r < 2; ++r) { CSRW(0x9c3, 0); spin(20000); CSRW(0x9c3, 1); spin(20000); }
  for (unsigned k = 0; k < 4; ++k) {
    evict();
    CSRW(0x9c3, 0); spin(20000);
    touch(0);
    if (k & 1) touch(1);
    if (k == 2) touch(2);
    touch(3 + k);
    CSRW(0x9c3, 1); spin(20000);
  }
  evict();
  uint64_t cold = touch(0) + touch(1);
  evict();
  uint64_t a0 = admitted();
  CSRW(0x9c3, 0); spin(150000);
  uint64_t adm = (admitted() - a0) & 0xffff;
  uint64_t rep = touch(0) + touch(1);
  uint64_t c2 = touch(2);
  uint64_t warm = touch(0) + touch(1);
  CSRW(0x9c3, 1);
  bp_print_string("DMULTI "); kv("admitted=", adm); kv("cold=", cold); kv("replayed=", rep);
  kv("warm=", warm); kv("w2=", c2); bp_print_string("\n");
  unsigned fail = 0;
  if (!(adm >= 2 * N - 8 && adm <= 2 * N + 8)) fail |= 1;   /* W[0] + W[1] only */
  if (!(rep * 2 < cold)) fail |= 2;
  if (!(c2 * 4 > cold)) fail |= 4;                         /* W[2] (one window) not replayed */
  bp_print_string((sink == 0x1234) ? "x\n" : "");
  if (fail) { kv("DMULTI fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec_dmulti\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec_dmulti\n");
  bp_finish(0);
  return 0;
}
