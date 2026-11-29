/* Replay latency before and after a Linux-like L2 write stress (bare metal).
 * Phase "pre" measures 208-line replay; then STRESS_ROUNDS of AMO bursts,
 * store streams and scattered dirty-line writebacks run (the write mix the
 * Linux kernel produces); phase "post" measures replay again. If the L2 dirty
 * filter saturates (queue overflow or sticky sets), replay falls back to the
 * blocking L2 and "post" is several times slower than "pre".
 *
 * Based on: Data-replay latency and concurrency microbenchmark (bare metal, M mode).
 *
 * For several line counts N: record N lines of buffer A into D footprint slot 0,
 * evict L1/L2 by scanning buffer B, trigger the D replay (CSR 0x9c3), and time
 * until the replay controller is idle with nothing outstanding or awaiting
 * install. Then time one load per line of A (replayed), and compare with the
 * same read cold (no replay) and warm (immediately repeated). The per-line
 * replay time and the replayed-read time separate "replay is slow" from
 * "replay installs nothing useful". Prints one LAT line per N.
 */
#include <stdint.h>
#include "bp_utils.h"

#define A_LINES 256
#define B_KIB 256
#ifdef HIGH_ADDR
/* Place the replayed buffer and the stress region where Linux user pages live
 * (about 40 MB into DRAM) instead of the low bare-metal image region. */
#define A ((volatile uint64_t *)(0x80000000UL + 0x2800000UL))
#else
static volatile uint64_t A[A_LINES * 8] __attribute__((aligned(4096)));
#endif
static volatile uint64_t B[B_KIB * 128] __attribute__((aligned(4096)));

static inline uint64_t cycles(void) {
  uint64_t v; __asm__ volatile("csrr %0, 0xcc0" : "=r"(v) : : "memory"); return v;
}
#define CSRW(a, v) __asm__ volatile("csrw " #a ", %0" : : "r"((uint64_t)(v)) : "memory")
#define CSRR(a) ({ uint64_t _v; __asm__ volatile("csrr %0, " #a : "=r"(_v) : : "memory"); _v; })

static void kv(char *k, uint64_t v) { bp_print_string(k); bp_hprint_uint64(v); bp_print_string(" "); }

static uint64_t evict(void) {
  uint64_t s = 0;
  for (unsigned i = 0; i < B_KIB * 128; i += 8) s += B[i];
  return s;
}
/* One load per line of A[0, n). */
static uint64_t touch(unsigned n, uint64_t *sum) {
  uint64_t s = 0, t0 = cycles();
  for (unsigned l = 0; l < n; ++l) s += A[l * 8];
  uint64_t t = cycles() - t0;
  *sum += s;
  return t;
}
static void record(unsigned n) {
  for (unsigned i = 0; i < n; ++i) {
    uint64_t a = (uintptr_t)&A[i * 8];
    CSRW(0x9c1, ((uint64_t)((i >> 5) & 0x1f) << 48) | ((uint64_t)(i & 0x1f) << 40) | a);
  }
  CSRW(0x9c2, 0 | ((uint64_t)(n & 0x3f) << 2) | ((uint64_t)(n >> 6) << 32));
}
/* status: bit0 sequence busy, [49:42] accepted triggers, [62:60] downstream
 * outstanding, [63] downstream line complete (awaiting install). */
static uint64_t wait_idle(uint64_t trig_before) {
  uint64_t t0 = cycles(), s;
  for (;;) {
    s = CSRR(0x9c3);
    uint64_t trig = (s >> 42) & 0xff;
    if (trig != trig_before && !(s & 1) && (s >> 60) == 0) break;
    if (cycles() - t0 > 4000000) { bp_print_string("LATTIMEOUT "); kv("s=", s); break; }
  }
  return cycles() - t0;
}


#ifndef STRESS_ROUNDS
#define STRESS_ROUNDS 4
#endif
#ifdef HIGH_ADDR
#define C ((volatile uint64_t *)(0x80000000UL + 0x2a00000UL))
#else
static volatile uint64_t C[512 * 128] __attribute__((aligned(4096)));  /* 512 KiB */
#endif
static void stress(void) {
  for (unsigned r = 0; r < STRESS_ROUNDS; ++r) {
    /* AMO bursts over 256 lines (spinlocks/atomics). */
    for (unsigned i = 0; i < 256 * 8; i += 8)
      __asm__ volatile("amoadd.d zero, %1, (%0)" : : "r"(&C[i]), "r"(1ULL) : "memory");
    /* memset-like stream: back-to-back stores, 64 KiB. */
    for (unsigned i = 0; i < 64 * 128; ++i) C[64 * 128 + i] = i;
    /* scattered stores over 512 KiB: dirty L1 lines written back to L2. */
    for (unsigned i = 0; i < 512 * 128; i += 8 * 7) C[i] += r;
    /* AMOs interleaved with stores to the same sets. */
    for (unsigned i = 0; i < 128; ++i) {
      __asm__ volatile("amoor.d zero, %1, (%0)" : : "r"(&C[i * 256]), "r"(2ULL) : "memory");
      C[i * 256 + 8] = i;
    }
  }
}

int main(void) {
  for (unsigned i = 0; i < A_LINES * 8; ++i) A[i] = i * 0x9e3779b97f4a7c15ULL;
  for (unsigned i = 0; i < B_KIB * 128; ++i) B[i] = i;
  uint64_t sink = 0;
  for (unsigned k = 0; k < 2; ++k) {
    unsigned n = 208;
    if (k == 1) stress();
    record(n);
    /* cold */
    sink += evict();
    uint64_t cold = touch(n, &sink);
    uint64_t warm = touch(n, &sink);
    /* replayed: two repetitions, keep the second (first warms the code path) */
    uint64_t rep = 0, rd = 0, l2d = 0;
    for (unsigned r = 0; r < 2; ++r) {
      sink += evict();
      uint64_t trig = (CSRR(0x9c3) >> 42) & 0xff;
      uint64_t mc0 = CSRR(0x805);
      uint64_t t0 = cycles();
      CSRW(0x9c3, 0);
      wait_idle(trig);
      rep = cycles() - t0;
      uint64_t mc1 = CSRR(0x805);
      l2d = ((mc1 >> 49) - (mc0 >> 49)) & 0x3fff;
      rd = touch(n, &sink);
    }
    bp_print_string(k ? "LAT post " : "LAT pre ");
    kv("n=", n); kv("replay=", rep); kv("replayed_read=", rd); kv("cold_read=", cold); kv("warm_read=", warm);
    kv("status=", CSRR(0x9c3)); kv("replay_l2miss=", l2d);
    bp_print_string("\n");
  }
  bp_print_string(sink == 0x1234 ? "x\n" : "");
  /* L2 dirty-filter status (BP_L2_FILTER_STATUS): [0] overflow, [7:1] sticky rows,
   * [20:8] D replay reads sent through the L2. */
  bp_print_string("FILTER "); kv("status=", CSRR(0x805) & 0x1fffff); bp_print_string("\n");
  bp_print_string("[BSG-PASS] l2dirty stress\n");
  bp_finish(0);
  return 0;
}
