/* Core cache-miss trace check (bare metal, M mode; BP_CACHE_MISS_TRACE=1).
 * CSR 0x805 write: bit0 arm, bit1 clear; read: [8:0] I count, [17:9] D count.
 * CSR 0x806 write selects a record (bit 8: D, bits 7:0: index); 0x807 reads it:
 * {cycle[63:32], msg_type, addr[33:6] in the low 28 bits}.
 * Arms the trace, misses on 8 cold data lines, disarms, misses on 4 more,
 * and expects exactly the 8 armed lines (in order) among the D records.
 * The Linux kernel uses this to learn the kernel-data lines its wake syscall
 * misses on (k52). */
#include <stdint.h>
#include "bp_utils.h"
#define CSRW(c, v) __asm__ volatile("csrw " #c ", %0" : : "r"((uint64_t)(v)) : "memory")
#define CSRR(c) ({ uint64_t _v; __asm__ volatile("csrr %0, " #c : "=r"(_v) : : "memory"); _v; })
static volatile uint64_t a[1024 * 8] __attribute__((aligned(4096)));
static void fail(const char *m, uint64_t v) {
  bp_print_string("[MTRACE] "); bp_print_string(m); bp_print_string(" "); bp_hprint_uint64(v);
  bp_print_string("\n[BSG-FAIL] miss trace\n"); bp_finish(1);
}
int main(void) {
  uint64_t s = 0;
  __asm__ volatile("fence.i" ::: "memory");  /* flushes L1 D: a[] is cold */
  CSRW(0x805, 3);                             /* clear + arm */
  for (unsigned i = 0; i < 8; ++i) s += a[(64 + 16 * i) * 8];
  CSRW(0x805, 0);                             /* disarm */
  for (unsigned i = 0; i < 4; ++i) s += a[(640 + 16 * i) * 8];
  uint64_t st = CSRR(0x805);
  unsigned nd = (st >> 9) & 0x1ff;
  bp_print_string("[MTRACE] status "); bp_hprint_uint64(st); bp_print_string("\n");
  if (nd < 8) fail("too few D records", nd);
  unsigned found = 0;
  for (unsigned r = 0; r < nd && found < 8; ++r) {
    CSRW(0x806, (1u << 8) | r);
    __asm__ volatile("nop; nop; nop" ::: "memory");
    uint64_t e = CSRR(0x807);
    uint64_t line = (e & 0xfffffffULL) << 6;
    if (line == ((uintptr_t)&a[(64 + 16 * found) * 8] & ~63ULL)) ++found;
    for (unsigned k = 0; k < 4; ++k)
      if (line == ((uintptr_t)&a[(640 + 16 * k) * 8] & ~63ULL)) fail("disarmed line logged", line);
  }
  if (found != 8) fail("armed lines found", found);
  if (s == 12345) bp_print_string("x");
  bp_print_string("[BSG-PASS] miss trace\n");
  bp_finish(0);
}
