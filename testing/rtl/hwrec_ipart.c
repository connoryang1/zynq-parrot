/* Partitioned HWREC code table (BP_REPLAY_HWREC_IPART). Bare metal, M mode;
 * build the model with BP_REPLAY_HWREC_URUN=0. Partition 0 learns code_a and
 * partition 1 learns code_b, each over its own silent learning windows
 * (CSR 0x5c0 value bit 0 = partition). Then:
 *  1. a partition-0 trigger brings code_a near warm and leaves code_b cold;
 *  2. a partition-1 trigger does the reverse;
 *  3. a partition-1 trigger issued while partition 0's replay is still
 *     running preempts it, so code_b is replayed (the shared table dropped a
 *     trigger that arrived while busy);
 *  4. a no-preempt trigger (bit 1) while partition 0 replays is dropped, so
 *     code_b stays cold.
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
static uint64_t x;
static void close_window(unsigned p) { CSRW(0x9c3, 2); CSRW(0x9c3, 3); CSRW(0x5c0, p); spin(100000); }
static void learn(unsigned p) {
  for (unsigned k = 0; k < ILEARN; ++k) { CSRW(0x5c0, p); spin(2000); }
  for (unsigned k = 0; k < 4; ++k) {
    x += evict_code(20 + k);
    CSRW(0x5c0, p);
    x += p ? code_b(30 + k) : code_a(30 + k);
    close_window(p);
  }
}
static uint64_t ta(void) { uint64_t t = cycles(); x += code_a(7); return cycles() - t; }
static uint64_t tb(void) { uint64_t t = cycles(); x += code_b(7); return cycles() - t; }

int main(void) {
  unsigned fail = 0;
  x += evict_code(1);
  learn(0);
  learn(1);
  x += evict_code(50); uint64_t cold_a = ta();
  x += evict_code(51); uint64_t cold_b = tb();
  /* 1: partition 0 */
  x += evict_code(52); CSRW(0x5c0, 0); spin(20000);
  uint64_t a0 = ta(), b0 = tb();
  /* 2: partition 1 */
  x += evict_code(53); CSRW(0x5c0, 1); spin(20000);
  uint64_t b1 = tb(), a1 = ta();
  uint64_t warm_a = ta(), warm_b = tb();
  /* 3: preempt */
  x += evict_code(54); CSRW(0x5c0, 0); CSRW(0x5c0, 1); spin(20000);
  uint64_t bp = tb();
  /* 4: no-preempt while busy */
  x += evict_code(55); CSRW(0x5c0, 0); CSRW(0x5c0, 3); spin(20000);
  uint64_t bn = tb();
  bp_print_string("IPART "); kv("cold_a=", cold_a); kv("cold_b=", cold_b); kv("a0=", a0); kv("b0=", b0);
  kv("b1=", b1); kv("a1=", a1); kv("warm_a=", warm_a); kv("warm_b=", warm_b); kv("preempt_b=", bp);
  kv("nopreempt_b=", bn); bp_print_string("\n");
  if (!(a0 * 2 < cold_a)) fail |= 1;        /* partition 0 replays code_a */
  if (!(b0 * 4 > cold_b * 3)) fail |= 2;    /* ... and not code_b */
  if (!(b1 * 2 < cold_b)) fail |= 4;        /* partition 1 replays code_b */
  if (!(a1 * 4 > cold_a * 3)) fail |= 8;    /* ... and not code_a */
  if (!(bp * 2 < cold_b)) fail |= 16;       /* preempting trigger replays code_b */
  if (!(bn * 4 > cold_b * 3)) fail |= 32;   /* no-preempt trigger is dropped while busy */
  if (x == 0x1234) bp_print_string("x\n");
  if (fail) { kv("IPART fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec_ipart\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec_ipart\n");
  bp_finish(0);
  return 0;
}
