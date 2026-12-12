/* Replay driven by hardware context switches (BP_REPLAY_CTXSLOT).
 * Three logical hardware contexts on two resident banks: U-mode user
 * contexts A (0) and B (1) and an S-mode kernel-service context S (2), as a
 * Linux kernel runs (CS_SERVICE_M=1 keeps it in M mode). Each
 * user turn works on its
 * own data and code, thrashes L1 I/D, then "calls" the service with a
 * hardware switch (CSR 0x800); the service touches shared and per-caller
 * kernel data and kernel code, then switches to the other user context:
 * A -> S -> B -> S -> A ... No software replay trigger is issued: every
 * replay comes from the hardware switch into a context, which replays that
 * context's learned slot (D slot = context ID, user code range for 0/1,
 * kernel code table for 2/3). Checks that after learning each context's
 * turn is at least 2x faster than cold, against unthrashed (warm) turns.
 * Build the model with BP_ZP_THREADS=2 BP_ZP_CONTEXTS=4 and the replay
 * defines (BP_REPLAY_HWREC, BP_REPLAY_HWREC_UCODE, BP_IPREFIX_ENTRIES=1024).
 */
#include <stdint.h>
#include "bp_utils.h"
#include "mt_seed.h"

#ifndef CS_PROGRESS
#define CS_PROGRESS 1
#endif
#define CS_ROUNDS 16  /* thrashed rounds; the first CS_COLD are pre-learning */
#define CS_COLD 2
#define CS_LEARNED 5  /* last CS_LEARNED thrashed rounds */
#define CS_WARM 4     /* then unthrashed rounds */
#define UD_LINES 96   /* 6 KiB of data per user context */
#define KS_LINES 32   /* kernel data shared by both callers */
#define KD_LINES 24   /* per-caller kernel data */
#define EV_KIB 160    /* > L1 D (128 KiB in this model) */
#define EVC_KIB 48    /* > L1 I */
#define CODE_KIB 4    /* code per context */

#define STR_(x) #x
#define STR(x) STR_(x)
#define CODE_BLOCK(name, kib, imm)                                              \
  static uint64_t __attribute__((noinline, aligned(64))) name(uint64_t x) {    \
    __asm__ volatile(".option push\n.option norvc\n.rept " STR(kib * 256)      \
                     "\naddi %0, %0, " #imm "\n.endr\n.option pop" : "+r"(x)); \
    return x;                                                                   \
  }
CODE_BLOCK(code_a, CODE_KIB, 1)
CODE_BLOCK(code_b, CODE_KIB, 2)
CODE_BLOCK(code_k, CODE_KIB, 3)
CODE_BLOCK(evict_code, EVC_KIB, 4)

static volatile uint64_t ud[2][UD_LINES * 8] __attribute__((aligned(64)));
static volatile uint64_t ks[KS_LINES * 8] __attribute__((aligned(64)));
static volatile uint64_t kd[2][KD_LINES * 8] __attribute__((aligned(64)));
static volatile uint64_t ev[EV_KIB * 128] __attribute__((aligned(4096)));
static uint64_t b_stack[512], s_stack[512];
static volatile unsigned round, caller, thrash = 1;
static uint64_t uw[2][CS_ROUNDS + CS_WARM], kw[2][CS_ROUNDS + CS_WARM];
static volatile uint64_t sink;

/* Labels are at most 7 characters: the simulator's NBF omits all-zero
 * dwords and its DRAM is not cleared, so a terminator alone in a dword reads
 * as garbage. */
static inline uint64_t cycles(void) { uint64_t v; __asm__ volatile("csrr %0, 0xcc0" : "=r"(v) :: "memory"); return v; }
static inline void ctx_switch(uint64_t c) { __asm__ volatile("csrw 0x800, %0" :: "r"(c) : "memory"); }
static void kv(char *k, uint64_t v) { bp_print_string(k); bp_hprint_uint64(v); bp_print_string(" "); }

static void __attribute__((noreturn)) user_loop(void) {
  unsigned t;
  { uint64_t c; __asm__ volatile("csrr %0, 0x800" : "=r"(c)); t = c & 1; }
  for (;;) {
    uint64_t x = 0, c0 = cycles();
    for (unsigned i = 0; i < UD_LINES; ++i) ud[t][i * 8] += 1;
    x += t ? code_b(x) : code_a(x);
    uw[t][round] = cycles() - c0 + (x & 0);
    if (thrash) {
      for (unsigned i = 0; i < EV_KIB * 128; i += 8) x += ev[i];
      x += evict_code(x);
    }
    sink = x;
    caller = t;
    ctx_switch(2);                    /* call the kernel service */
  }
}

/* Drop this context to privilege mode mpp (0 = U, 1 = S) at entry. */
static void __attribute__((noreturn)) trap_fail(void);
static void __attribute__((noreturn)) drop_to(uint64_t entry, uint64_t mpp) {
  uint64_t st;
  __asm__ volatile("csrw mtvec, %0" :: "r"((uint64_t)trap_fail));
  __asm__ volatile("csrw mcounteren, %0" :: "r"(-1ull));
  __asm__ volatile("csrw scounteren, %0" :: "r"(-1ull));
  __asm__ volatile("csrw mepc, %0" :: "r"(entry));
  __asm__ volatile("csrr %0, mstatus" : "=r"(st));
  __asm__ volatile("csrw mstatus, %0\n mret" :: "r"((st & ~(3ull << 11)) | (mpp << 11)) : "memory");
  __builtin_unreachable();
}
static void __attribute__((noreturn)) to_user(void) { drop_to((uint64_t)user_loop, 0); }

static void __attribute__((noreturn)) trap_fail(void) {
  uint64_t c, e; __asm__ volatile("csrr %0, mcause\n csrr %1, mepc" : "=r"(c), "=r"(e));
  kv("CTXSW trap mcause=", c); kv("mepc=", e); bp_print_string("\n[BSG-FAIL] mt_hwrec_ctxsw\n"); bp_finish(1);
  for (;;) ;
}

static uint64_t avg(uint64_t *v, unsigned lo, unsigned hi) {
  uint64_t s = 0; for (unsigned i = lo; i < hi; ++i) s += v[i]; return s / (hi - lo);
}

static void __attribute__((noreturn)) report(void) {
  unsigned fail = 0;
  for (unsigned k = 0; k < 4; ++k) {
    uint64_t *v = k < 2 ? uw[k] : kw[k - 2];
    uint64_t cold = avg(v, 0, CS_COLD), lrn = avg(v, CS_ROUNDS - CS_LEARNED, CS_ROUNDS),
             warm = avg(v, CS_ROUNDS, CS_ROUNDS + CS_WARM);
    bp_print_string("CTXSW ");
    bp_print_string(k == 0 ? "A" : k == 1 ? "B" : k == 2 ? "S(A)" : "S(B)");
    kv(" cold=", cold); kv("lrn=", lrn); kv("warm=", warm);
    bp_print_string("rounds:");
    for (unsigned r = 0; r < CS_ROUNDS + CS_WARM; ++r) kv(" ", v[r]);
    bp_print_string("\n");
    if (!(cold > warm * 3)) fail |= 1 << (2 * k);     /* the thrash evicts it */
    if (!(lrn * 2 < cold)) fail |= 2 << (2 * k);      /* replay recovers it */
  }
  if (fail) { kv("CTXSW fail=", fail); bp_print_string("\n[BSG-FAIL] mt_hwrec_ctxsw\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] mt_hwrec_ctxsw\n");
  bp_finish(0);
  for (;;) ;
}

#ifndef CS_SERVICE_M
#define CS_SERVICE_M 0
#endif
static void __attribute__((noreturn)) service(void);
static void __attribute__((noreturn)) to_service(void) {
  if (CS_SERVICE_M) service();
  drop_to((uint64_t)service, 1);
}

static void __attribute__((noreturn)) service(void) {
  for (;;) {
    unsigned c = caller;
    uint64_t x = 0, c0 = cycles();
    for (unsigned i = 0; i < KS_LINES; ++i) ks[i * 8] += 1;
    for (unsigned i = 0; i < KD_LINES; ++i) kd[c][i * 8] += 1;
    x += code_k(x);
    kw[c][round] = cycles() - c0 + (x & 0);
    sink = x;
    if (c == 1) {
      if (CS_PROGRESS) bp_print_string(".");   /* progress: one dot per round */
      if (++round == CS_ROUNDS) thrash = 0;
      if (round == CS_ROUNDS + CS_WARM) report();
    }
    ctx_switch(c ^ 1);                /* return to the other user context */
  }
}

int main(void) {
  /* Leave the simulator CRT's debug mode (prv stays M) so mret reaches U. */
  __asm__ volatile("csrr t0, dcsr\n ori t0, t0, 3\n csrw dcsr, t0\n"
                   "la t0, 1f\n csrw dpc, t0\n dret\n1:" ::: "t0", "memory");
  __asm__ volatile("csrw mtvec, %0" :: "r"((uint64_t)trap_fail));
  seed_thread(1, &b_stack[512], (uint64_t)to_user);
  seed_thread(2, &s_stack[512], (uint64_t)to_service);
  to_user();
}
