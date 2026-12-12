/* BP_MISS_LOG capture check (bare metal, M mode). Not armed: 4 cold lines
 * (must not log). Armed: 8 cold data lines, a cold 1 KiB code block
 * (16 lines), marker 0x7f5, a 16-line data replay, then disarm and 4 more
 * cold lines (must not log). Expect in MISSLOG_SIM: >= 8 type 2 (D miss),
 * >= 16 type 1 (I miss), one type 3 addr 7f5, 16 type 4 (D replay). */
#include <stdint.h>
#include "bp_utils.h"
#define STR_(x) #x
#define STR(x) STR_(x)
static volatile uint64_t a[1024 * 8] __attribute__((aligned(4096)));  /* 64 KiB: start-up zeroing evicts its first lines */
static volatile uint64_t r[16 * 8] __attribute__((aligned(4096)));
static uint64_t __attribute__((noinline, aligned(64))) code(uint64_t x) {
  __asm__ volatile(".option push\n.option norvc\n.rept 256\naddi %0, %0, 1\n.endr\n.option pop" : "+r"(x));
  return x;
}
#define HINT(imm) __asm__ volatile("andi x0, x0, " STR(imm) ::: "memory")
#define CSRW(c, v) __asm__ volatile("csrw " #c ", %0" : : "r"((uint64_t)(v)) : "memory")
#define CSRR(c) ({ uint64_t _v; __asm__ volatile("csrr %0, " #c : "=r"(_v) : : "memory"); _v; })
int main(void) {
  uint64_t s = 0;
  for (unsigned i = 0; i < 4; ++i) s += a[(48 + i) * 8];          /* not armed */
  for (unsigned i = 0; i < 16; ++i)                                /* data slot 0: r[] */
    CSRW(0x9c1, ((uint64_t)((i >> 5) & 0x1f) << 48) | ((uint64_t)(i & 0x1f) << 40) | (uintptr_t)&r[i * 8]);
  CSRW(0x9c2, 0 | ((uint64_t)16 << 2));
  __asm__ volatile("fence.i" ::: "memory");  /* flushes L1 D too: a[] is cold */
  HINT(0x7f0);
  for (unsigned i = 0; i < 8; ++i) s += a[i * 8];
  s += code(s);
  HINT(0x7f5);
  CSRW(0x9c3, 0);
  for (unsigned n = 0; n < 65536; ++n) if (!(CSRR(0x9c3) & (0xfUL | (7UL << 60)))) break;
  HINT(0x7f1);
  for (unsigned i = 0; i < 4; ++i) s += a[(56 + i) * 8];          /* disarmed */
  bp_print_string("MISSLOG test done "); bp_hprint_uint64(s); bp_print_string("\n[BSG-PASS] miss log test\n");
  bp_finish(0);
}
