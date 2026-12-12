/* Kernel-way I-cache partition (BP_ICACHE_KWAYS). Bare metal, M mode; build
 * the model with BP_ICACHE_KWAYS=4 BP_ICACHE_KLO_MB=2048 BP_ICACHE_KHI_MB=2049,
 * so this program's own text (first MiB of DRAM) is the "kernel" range and
 * code copied into a 1 MiB-aligned buffer above it is "user". Then:
 *  1. user code larger than the cache must not evict kernel-range code_a;
 *  2. kernel-range code larger than the cache must not evict user code ublk;
 *  3. kernel-range code larger than the cache does evict code_a (sanity).
 */
#include <stdint.h>
#include "bp_utils.h"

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
CODE_BLOCK(code_u, BLK_KIB, 2)
CODE_BLOCK(evict_code, EVICT_CODE_KIB, 3)

typedef uint64_t (*fn_t)(uint64_t);
static uint32_t ubuf[(BLK_KIB + EVICT_CODE_KIB + 8) * 256] __attribute__((aligned(1 << 20)));

#define CSRR(a) ({ uint64_t _v; __asm__ volatile("csrr %0, " #a : "=r"(_v) : : "memory"); _v; })
static inline uint64_t cycles(void) { return CSRR(0xcc0); }
static void kv(char *k, uint64_t v) { bp_print_string(k); bp_hprint_uint64(v); bp_print_string(" "); }
static uint64_t x;
static fn_t copy_fn(uint32_t *dst, fn_t src, unsigned kib) {
  const uint32_t *s = (const uint32_t *)src;
  for (unsigned i = 0; i < kib * 256 + 16; ++i) dst[i] = s[i];   /* body + epilogue */
  __asm__ volatile("fence.i" ::: "memory");
  return (fn_t)dst;
}
static uint64_t t(fn_t f) { uint64_t t0 = cycles(); x += f(7); return cycles() - t0; }

int main(void) {
  unsigned fail = 0;
  if (((uintptr_t)ubuf >> 20) < 2049) { kv("ubuf=", (uintptr_t)ubuf); fail |= 64; }   /* outside the sim kernel range */
  fn_t ublk = copy_fn(ubuf, code_u, BLK_KIB);
  fn_t uevict = copy_fn(ubuf + (BLK_KIB + 4) * 256, evict_code, EVICT_CODE_KIB);
  x += evict_code(1);
  uint64_t cold_a = t(code_a), warm_a = t(code_a);
  x += evict_code(2);
  uint64_t cold_u = t(ublk), warm_u = t(ublk);
  /* 1: user eviction keeps kernel code */
  x += code_a(3); x += uevict(4); x += uevict(5);
  uint64_t a_after_u = t(code_a);
  /* 2: kernel eviction keeps user code */
  x += ublk(6); x += evict_code(7); x += evict_code(8);
  uint64_t u_after_k = t(ublk);
  /* 3: kernel eviction evicts kernel code */
  x += code_a(9); x += evict_code(10); x += evict_code(11);
  uint64_t a_after_k = t(code_a);
  bp_print_string("KWAYS "); kv("cold_a=", cold_a); kv("warm_a=", warm_a); kv("cold_u=", cold_u);
  kv("warm_u=", warm_u); kv("a_after_u=", a_after_u); kv("u_after_k=", u_after_k);
  kv("a_after_k=", a_after_k); bp_print_string("\n");
  if (!(a_after_u * 2 < cold_a)) fail |= 1;
  if (!(u_after_k * 2 < cold_u)) fail |= 2;
  if (!(a_after_k * 4 > cold_a * 3)) fail |= 4;
  if (x == 0x1234) bp_print_string("x\n");
  if (fail) { kv("KWAYS fail=", fail); bp_print_string("\n[BSG-FAIL] icache_kways\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] icache_kways\n");
  bp_finish(0);
  return 0;
}
