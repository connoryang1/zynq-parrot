/* Replay race stress (bare metal, M mode): look for a hang or wrong data
 * when a replay is in flight while the core does what a Linux switch path
 * does. Two programs (slots 0 and 1) each own a 12 KiB read-mostly working
 * set and a 1 KiB "kernel stack" that is written every turn; both are in the
 * program's data replay list, plus its code in the code table. Each turn
 * triggers a replay and then, chosen pseudo-randomly, one of:
 *   0 demand scan of the replayed lines at once      4 re-trigger the same slot
 *   1 fence.i (full L1 D flush on BlackParrot)       5 streaming eviction
 *   2 stores to replayed lines (stack and data)      6 AMOs to replayed lines
 *   3 trigger the other slot (overlapping replays)   7 drain-poll, then scan
 *   8 flush, trigger, then run the slot's replayed code after 0-15 nops
 *     (demand fetch racing the I replay of the same lines, as the Linux
 *     switch_mm freeze: the fetch of the next code line right after the
 *     trigger never completed)
 * followed by full data checks. A hang shows as a simulation timeout.
 * Knobs: ITERS, SEED.
 */
#include <stdint.h>
#include "bp_utils.h"

#ifndef ITERS
#define ITERS 96
#endif
#ifndef SEED
#define SEED 1
#endif

#define STR_(x) #x
#define STR(x) STR_(x)
#define W(kib) ((kib) * 128)
#define HOT_KIB 12
#define KST_KIB 1
#define STREAM_KIB 40

static volatile uint64_t hot[2][W(HOT_KIB)] __attribute__((aligned(4096)));
static volatile uint64_t kst[2][W(KST_KIB)] __attribute__((aligned(4096)));
static volatile uint64_t stream[W(STREAM_KIB)] __attribute__((aligned(4096)));

#define CODE_BLOCK(name, kib, imm)                                              \
  static uint64_t __attribute__((noinline, aligned(64))) name(uint64_t x) {    \
    __asm__ volatile(".option push\n.option norvc\n.rept " STR(kib * 256)      \
                     "\naddi %0, %0, " #imm "\n.endr\n.option pop" : "+r"(x)); \
    return x;                                                                   \
  }
CODE_BLOCK(code_a, 2, 1)
CODE_BLOCK(code_b, 2, 2)
typedef uint64_t (*code_fn)(uint64_t);
static const code_fn code[2] = {code_a, code_b};

#define CSRW(a, v) __asm__ volatile("csrw " #a ", %0" : : "r"((uint64_t)(v)) : "memory")
#define CSRR(a) ({ uint64_t _v; __asm__ volatile("csrr %0, " #a : "=r"(_v) : : "memory"); _v; })

static void fail(unsigned code_, uint64_t it) {
  bp_print_string("[BSG-FAIL] race check "); bp_hprint_uint64(code_);
  bp_print_string(" iter "); bp_hprint_uint64(it); bp_print_string("\n");
  bp_finish(1);
}

static unsigned i_start[2], i_count[2], d_count[2], n_i;
static void rec_i(const void *p, unsigned bytes) {
  uintptr_t a = (uintptr_t)p & ~63UL, e = (uintptr_t)p + bytes;
  for (; a < e && n_i < 256; a += 64, ++n_i)
    CSRW(0x7c1, ((uint64_t)n_i << 56) | a);
}
static void rec_d(unsigned slot, const volatile void *p, unsigned bytes) {
  uintptr_t a = (uintptr_t)p & ~63UL, e = (uintptr_t)p + bytes;
  for (; a < e && d_count[slot] < 256; a += 64, ++d_count[slot]) {
    unsigned n = d_count[slot];
    CSRW(0x9c1, ((uint64_t)slot << 45) | ((uint64_t)((n >> 5) & 0x1f) << 48)
                | ((uint64_t)(n & 0x1f) << 40) | a);
  }
}
static void replay(unsigned p) {
  CSRW(0x9c3, p);
  CSRW(0x5c0, (1ULL << 63) | ((uint64_t)i_count[p] << 8) | i_start[p]);
}
static void drain(void) {
  for (unsigned n = 0; n < 65536; ++n)
    if (!(CSRR(0x9c3) & (0xfUL | (7UL << 60)))) break;
}

static uint64_t hval(unsigned p, unsigned i) { return (i + 7 * p) * 0x9e3779b97f4a7c15ULL; }
static uint64_t kver[2];  /* every kst[p][i] == kver[p] ^ i */

static void check_all(uint64_t it) {
  for (unsigned p = 0; p < 2; ++p) {
    for (unsigned i = 0; i < W(HOT_KIB); ++i)
      if (hot[p][i] != hval(p, i)) fail(0x10 + p, it);
    for (unsigned i = 0; i < W(KST_KIB); ++i)
      if (kst[p][i] != (kver[p] ^ i)) fail(0x20 + p, it);
    if (code[p](it) != it + (p + 1) * 512) fail(0x30 + p, it);
  }
}
static void write_kst(unsigned p) {
  kver[p] += 0x1234567ULL;
  for (unsigned i = 0; i < W(KST_KIB); ++i) kst[p][i] = kver[p] ^ i;
}

int main(void) {
  for (unsigned p = 0; p < 2; ++p) {
    for (unsigned i = 0; i < W(HOT_KIB); ++i) hot[p][i] = hval(p, i);
    kver[p] = 0x5a5a0000ULL + p;
    for (unsigned i = 0; i < W(KST_KIB); ++i) kst[p][i] = kver[p] ^ i;
  }
  for (unsigned i = 0; i < W(STREAM_KIB); ++i) stream[i] = i;
  for (unsigned p = 0; p < 2; ++p) {
    i_start[p] = n_i;
    rec_i((const void *)code[p], 2 * 1024 + 64);
    i_count[p] = n_i - i_start[p];
    rec_d(p, kst[p], sizeof(kst[p]));
    rec_d(p, hot[p], sizeof(hot[p]));
    CSRW(0x9c2, p | ((uint64_t)(d_count[p] & 0x3f) << 2) | ((uint64_t)(d_count[p] >> 6) << 32));
  }
  CSRW(0x7c2, n_i);

  uint64_t lfsr = 0x9e3779b97f4a7c15ULL * SEED + 1, acts[9] = {0};
  for (uint64_t it = 0; it < ITERS; ++it) {
    unsigned p = it & 1;
    lfsr ^= lfsr << 13; lfsr ^= lfsr >> 7; lfsr ^= lfsr << 17;
    unsigned a = ((lfsr >> 24) % 3 == 0) ? 8 : (lfsr & 7), j = (lfsr >> 8) % W(HOT_KIB);
    ++acts[a];
    write_kst(p);            /* the stack is dirty in L1 when its replay starts */
    if (a == 8) __asm__ volatile("fence.i" ::: "memory");  /* replayed code is cold */
    replay(p);
    switch (a) {
      case 0: { uint64_t s = 0; for (unsigned i = 0; i < W(HOT_KIB); i += 8) s += hot[p][i]; (void)s; break; }
      case 1: __asm__ volatile("fence.i" ::: "memory"); break;
      case 2: write_kst(p); hot[p][j] = hval(p, j); hot[p ^ 1][j] = hval(p ^ 1, j); break;
      case 3: replay(p ^ 1); write_kst(p ^ 1); break;
      case 4: replay(p); break;
      case 5: { uint64_t s = 0; for (unsigned i = 0; i < W(STREAM_KIB); i += 8) s += stream[i]; (void)s; break; }
      case 6: {
        for (unsigned i = 0; i < W(KST_KIB); i += 8) {
          uint64_t old;
          __asm__ volatile("amoadd.d %0, %2, (%1)" : "=r"(old) : "r"(&kst[p][i]), "r"(0ULL) : "memory");
          (void)old;
        }
        break;
      }
      case 7: drain(); break;
      case 8: {
        unsigned d = (lfsr >> 28) & 15;
        while (d--) __asm__ volatile("nop");
        if (code[p](it) != it + (p + 1) * 512) fail(0x40 + p, it);
        break;
      }
    }
    if ((lfsr >> 20) & 1) __asm__ volatile("fence.i" ::: "memory");
    check_all(it);
  }
  bp_print_string("RACE acts ");
  for (unsigned a = 0; a < 9; ++a) { bp_hprint_uint64(acts[a]); bp_print_string(" "); }
  bp_print_string("\n[BSG-PASS] replay race stress\n");
  bp_finish(0);
}
