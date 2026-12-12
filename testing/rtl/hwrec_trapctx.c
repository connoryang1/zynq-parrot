/* Trap-inferred service contexts (BP_REPLAY_TRAPCTX). The program issues no
 * replay CSR writes at all: an S-mode "kernel" with the RISC-V Linux sscratch
 * convention (sscratch holds the current task pointer while in U mode, 0 in
 * the kernel) runs two U-mode threads that ping-pong through WAKE/WAIT ecalls.
 * Each user turn works on its own data, then thrashes L1 I/D; each kernel
 * episode works on the task's kernel data. The hardware must infer the
 * caller from sscratch, the service from the ecall site, and fire the
 * per-thread kernel/user replay itself, so learned rounds beat cold rounds.
 * Build the model with BP_REPLAY_HWREC, BP_REPLAY_HWREC_UCODE,
 * BP_REPLAY_TRAPCTX and BP_IPREFIX_ENTRIES=1024.
 */
#include <stdint.h>
#include "bp_utils.h"

#ifndef TC_REMAP
#define TC_REMAP 0
#endif
/* TC_REMAP=1: thread A moves to a fresh buffer at round TC_REMAP_AT, and the
 * kernel issues an address-specific sfence.vma for it (as Linux does when a
 * page fault installs the new page), so A's learned slot is stale. */
#define TC_REMAP_AT 9
#if TC_REMAP
#define TC_ROUNDS 24
#else
#define TC_ROUNDS 16        /* thrashed rounds; the first TC_COLD are pre-learning */
#endif
#define TC_COLD 2
#define TC_LEARNED 5        /* last TC_LEARNED thrashed rounds */
#define TC_WARM 4           /* then unthrashed rounds */
#define UD_LINES 64      /* per-thread user data (4 KiB) */
#define KD_LINES 32      /* per-task kernel data (2 KiB) */
#define EV_KIB 160        /* > L1 D (128 KiB in this model) and L2 */
#define EVC_KIB 40
#ifndef TC_MIDTRAP
#define TC_MIDTRAP 0
#endif
#define NR_WAKE 1
#define NR_WAIT 2

#define STR_(x) #x
#define STR(x) STR_(x)
#define CSRR(a) ({ uint64_t _v; __asm__ volatile("csrr %0, " #a : "=r"(_v) : : "memory"); _v; })
#define CSRW(a, v) __asm__ volatile("csrw " #a ", %0" : : "r"((uint64_t)(v)) : "memory")
static inline uint64_t cycles(void) { return CSRR(0xcc0); }
static void kv(char *k, uint64_t v) { bp_print_string(k); bp_hprint_uint64(v); bp_print_string(" "); }

/* task layout used by the assembly below: regs[32] (x0..x31), sepc, ksp */
struct task { uint64_t regs[32]; uint64_t sepc, ksp; uint64_t kd[KD_LINES * 8] __attribute__((aligned(64))); };
#define T_SEPC (32 * 8)
#define T_KSP (33 * 8)
static struct task tasks[2] __attribute__((aligned(4096)));
static uint8_t kstack[2][4096] __attribute__((aligned(64)));
static uint8_t ustack[2][4096] __attribute__((aligned(64)));
static volatile uint64_t ud[2][UD_LINES * 8] __attribute__((aligned(4096)));
static volatile uint64_t ud2[UD_LINES * 8] __attribute__((aligned(4096)));
static volatile uint64_t ev[EV_KIB * 128] __attribute__((aligned(4096)));
volatile int thrash = 1;
static uint64_t rt[TC_ROUNDS + TC_WARM], kt[TC_ROUNDS + TC_WARM];
volatile uint64_t uw[2][TC_ROUNDS + TC_WARM + 2];  /* user work phase, written in U mode */
static volatile unsigned round;
static unsigned fail;
static uint64_t last_wait, kstart;

#define CODE_BLOCK(name, kib, imm)                                              \
  static uint64_t __attribute__((noinline, aligned(64))) name(uint64_t x) {    \
    __asm__ volatile(".option push\n.option norvc\n.rept " STR(kib * 256)      \
                     "\naddi %0, %0, " #imm "\n.endr\n.option pop" : "+r"(x)); \
    return x;                                                                   \
  }
CODE_BLOCK(evict_code, EVC_KIB, 3)

/* ---- U mode ---- */
static inline long sys(long nr) {
  register long a7 __asm__("a7") = nr; register long a0 __asm__("a0");
  __asm__ volatile("ecall" : "=r"(a0) : "r"(a7) : "memory");
  return a0;
}
static void __attribute__((noinline)) uthread(long t) {
  uint64_t x = 0;
  for (;;) {
    volatile uint64_t *b = (TC_REMAP && t == 0 && round >= TC_REMAP_AT) ? ud2 : ud[t];
    uint64_t c0; __asm__ volatile("csrr %0, 0xc00" : "=r"(c0));
    for (unsigned i = 0; i < UD_LINES; ++i) {
      b[i * 8] += 1;
#if TC_MIDTRAP
      /* A non-ecall trap in the middle of the work, returned to the same
       * task (like a Linux timer interrupt that does not preempt). */
      if (i == UD_LINES / 2) __asm__ volatile(".word 0" ::: "memory");
#endif
    }
    uint64_t c1; __asm__ volatile("csrr %0, 0xc00" : "=r"(c1) : "r"(b[(UD_LINES - 1) * 8]));
    uw[t][round] = c1 - c0;
    if (thrash) {
      for (unsigned i = 0; i < EV_KIB * 128; i += 8) x += ev[i];
      x += evict_code(x);
    }
    ud[t][1] = x;
    sys(NR_WAKE);
    sys(NR_WAIT);
  }
}

/* ---- S mode: trap entry/exit in the Linux style ---- */
struct task *s_handle(struct task *cur);
__asm__(".pushsection .text\n.balign 64\n.globl s_trap\ns_trap:\n"
        "csrrw tp, sscratch, tp\n"           /* tp = task, sscratch = user tp */
        "sd sp, 2*8(tp)\n ld sp, " STR(T_KSP) "(tp)\n"
        "sd x1, 1*8(tp)\n sd x3, 3*8(tp)\n"
        "sd x5, 5*8(tp)\n sd x6, 6*8(tp)\n sd x7, 7*8(tp)\n sd x8, 8*8(tp)\n"
        "sd x9, 9*8(tp)\n sd x10, 10*8(tp)\n sd x11, 11*8(tp)\n sd x12, 12*8(tp)\n"
        "sd x13, 13*8(tp)\n sd x14, 14*8(tp)\n sd x15, 15*8(tp)\n sd x16, 16*8(tp)\n"
        "sd x17, 17*8(tp)\n sd x18, 18*8(tp)\n sd x19, 19*8(tp)\n sd x20, 20*8(tp)\n"
        "sd x21, 21*8(tp)\n sd x22, 22*8(tp)\n sd x23, 23*8(tp)\n sd x24, 24*8(tp)\n"
        "sd x25, 25*8(tp)\n sd x26, 26*8(tp)\n sd x27, 27*8(tp)\n sd x28, 28*8(tp)\n"
        "sd x29, 29*8(tp)\n sd x30, 30*8(tp)\n sd x31, 31*8(tp)\n"
        "csrr t0, sscratch\n sd t0, 4*8(tp)\n csrw sscratch, x0\n"
        "csrr t0, sepc\n sd t0, " STR(T_SEPC) "(tp)\n"
        "mv a0, tp\n call s_handle\n"
        ".globl s_ret\ns_ret:\n"            /* a0 = task to run */
        "mv tp, a0\n ld sp, " STR(T_KSP) "(tp)\n"
        "ld t0, " STR(T_SEPC) "(tp)\n csrw sepc, t0\n"
        "li t0, 0x100\n csrc sstatus, t0\n"  /* SPP = U */
        "csrw sscratch, tp\n"
        "ld x1, 1*8(tp)\n ld x3, 3*8(tp)\n"
        "ld x5, 5*8(tp)\n ld x6, 6*8(tp)\n ld x7, 7*8(tp)\n ld x8, 8*8(tp)\n"
        "ld x9, 9*8(tp)\n ld x10, 10*8(tp)\n ld x11, 11*8(tp)\n ld x12, 12*8(tp)\n"
        "ld x13, 13*8(tp)\n ld x14, 14*8(tp)\n ld x15, 15*8(tp)\n ld x16, 16*8(tp)\n"
        "ld x17, 17*8(tp)\n ld x18, 18*8(tp)\n ld x19, 19*8(tp)\n ld x20, 20*8(tp)\n"
        "ld x21, 21*8(tp)\n ld x22, 22*8(tp)\n ld x23, 23*8(tp)\n ld x24, 24*8(tp)\n"
        "ld x25, 25*8(tp)\n ld x26, 26*8(tp)\n ld x27, 27*8(tp)\n ld x28, 28*8(tp)\n"
        "ld x29, 29*8(tp)\n ld x30, 30*8(tp)\n ld x31, 31*8(tp)\n"
        "ld sp, 2*8(tp)\n ld tp, 4*8(tp)\n sret\n.popsection\n");
extern char s_trap[];
void s_ret(struct task *t);

static void kwork(struct task *t, unsigned lines) {
  for (unsigned i = 0; i < lines; ++i) t->kd[i * 8] += 1;
}
static uint64_t avg(uint64_t *a, unsigned lo, unsigned n) {
  uint64_t s = 0; for (unsigned i = 0; i < n; ++i) s += a[lo + i]; return s / n;
}
static void finish(void) {
  uint64_t cold = avg(rt, 1, TC_COLD), lrn = avg(rt, TC_ROUNDS - TC_LEARNED, TC_LEARNED), warm = avg(rt, TC_ROUNDS + 1, TC_WARM - 1);
  uint64_t kcold = avg(kt, 1, TC_COLD), klrn = avg(kt, TC_ROUNDS - TC_LEARNED, TC_LEARNED), kwarm = avg(kt, TC_ROUNDS + 1, TC_WARM - 1);
  bp_print_string("TRAPCTX rounds:");
  for (unsigned i = 0; i < TC_ROUNDS + TC_WARM; ++i) { bp_print_string(" "); bp_hprint_uint64(rt[i]); }
  uint64_t ucold = avg((uint64_t *)uw[0], 1, TC_COLD), ulrn = avg((uint64_t *)uw[0], TC_ROUNDS - TC_LEARNED, TC_LEARNED), uwarm = avg((uint64_t *)uw[0], TC_ROUNDS + 1, TC_WARM - 1);
  uint64_t bcold = avg((uint64_t *)uw[1], 1, TC_COLD), blrn = avg((uint64_t *)uw[1], TC_ROUNDS - TC_LEARNED, TC_LEARNED);
  bp_print_string("\nTRAPCTX_R "); kv("cold=", cold); kv("learned=", lrn); kv("warm=", warm);
  bp_print_string("\nTRAPCTX_K "); kv("kcold=", kcold); kv("klearned=", klrn); kv("kwarm=", kwarm);
  bp_print_string("\nTRAPCTX_U "); kv("ucold=", ucold); kv("ulearned=", ulrn); kv("uwarm=", uwarm); kv("bcold=", bcold); kv("blearned=", blrn);
  if (TC_REMAP) { bp_print_string("\nUA:"); for (unsigned i = 0; i < TC_ROUNDS + TC_WARM; ++i) kv(" ", uw[0][i]); }
  bp_print_string("\nTRAPCTX_S ");
  kv("dst=", CSRR(0x9c3)); kv("ist=", CSRR(0x5c0)); bp_print_string("\n");
  if (!(ulrn * 2 < ucold)) fail |= 1;        /* thread A's user data replayed at switch-in */
  if (!(blrn * 2 < bcold)) fail |= 2;        /* thread B's too */
  if (!(klrn * 2 < kcold)) fail |= 4;        /* kernel episode data replayed */
  if (!(ucold > uwarm * 3)) fail |= 8;       /* sanity: the thrash evicts user data */
  if (fail) { kv("TRAPCTX fail=", fail); bp_print_string("\n[BSG-FAIL] hwrec_trapctx\n"); bp_finish(1); }
  bp_print_string("[BSG-PASS] hwrec_trapctx\n");
  bp_finish(0);
}

static int remapped;
struct task *s_handle(struct task *cur) {
  uint64_t cause = CSRR(scause);
  if (TC_MIDTRAP && cause == 2) { cur->sepc += 4; return cur; }
  if (cause != 8) { kv("TRAPCTX bad scause=", cause); kv("sepc=", CSRR(sepc)); bp_print_string("\n[BSG-FAIL] hwrec_trapctx\n"); bp_finish(1); }
  struct task *other = &tasks[cur == &tasks[0]];
  uint64_t nr = cur->regs[17], t0 = cycles();
  cur->sepc += 4;
  kwork(cur, KD_LINES);
  if (TC_REMAP && nr == NR_WAKE && cur == &tasks[0] && round == TC_REMAP_AT && !remapped) {
    remapped = 1;
    __asm__ volatile("sfence.vma %0" :: "r"((uint64_t)ud2) : "memory");
  }
  if (nr == NR_WAKE) { kwork(other, 8); kstart += cycles() - t0; return cur; }
  /* NR_WAIT: switch to the other task; task 0's WAIT closes a round */
  if (cur == &tasks[0]) {
    if (last_wait) { rt[round] = t0 - last_wait; kt[round] = kstart; ++round; }
    last_wait = t0; kstart = 0;
    if (round == TC_ROUNDS) thrash = 0;
    if (round == TC_ROUNDS + TC_WARM) finish();
  }
  kstart += cycles() - t0;
  return other;
}

static void leave_debug(void) {
  __asm__ volatile("la t0, 1f\n csrw 0x7b1, t0\n dret\n1:\n" ::: "t0", "memory");
}
static void s_main(void) {
  for (int t = 0; t < 2; ++t) {
    tasks[t].sepc = (uint64_t)uthread;
    tasks[t].regs[10] = t;
    tasks[t].regs[2] = (uint64_t)&ustack[t][4096];
    tasks[t].ksp = (uint64_t)&kstack[t][4096];
  }
  __asm__ volatile("mv t0, gp\n sd t0, 3*8(%0)\n sd t0, 3*8(%1)" : : "r"(&tasks[0]), "r"(&tasks[1]) : "t0", "memory");
  CSRW(stvec, s_trap);
  s_ret(&tasks[0]);
}
int main(void) {
  leave_debug();
  CSRW(medeleg, (1 << 8) | (TC_MIDTRAP ? 1 << 2 : 0));                    /* U-mode ecall -> S */
  CSRW(mcounteren, 7); CSRW(scounteren, 7); /* U-mode rdcycle */
  CSRW(satp, 0);
  CSRW(mepc, s_main);
  __asm__ volatile("li t0, 0x1800\n csrc mstatus, t0\n li t0, 0x800\n csrs mstatus, t0\n mret" ::: "t0", "memory");
  return 0;
}
