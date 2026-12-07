/* SPDX-License-Identifier: GPL-2.0
 * Address record/replay across a Linux futex handoff (draft kernel patch 0031).
 *
 * A latency-critical foreground (parent) and a cache-polluting background
 * (child) alternate through a futex, as in scheduler_retained_fgbg_benchmark.
 * The foreground registers its data footprint once with
 * PR_BP_REPLAY_FOOTPRINT: every 64-byte line of its workload buffer, its
 * shared handoff page and the top of its user stack, optionally preceded by
 * its own kernel switch state (top of kernel stack, head of task_struct). The
 * firmware already holds the kernel switch-path code lines.
 *
 * Cells (ABBA alternation against "off" in every repeat):
 *   off    : footprint registered, replay disabled (mode 0); paired control.
 *   wake   : mode 10, data slot + code prefix triggered in try_to_wake_up(),
 *            i.e. when the background wakes the foreground, before the
 *            background finishes its turn (the earlier trigger).
 *   switch : mode 16, same lanes triggered in context_switch() to the
 *            foreground (end of the background's turn).
 * Suffix "+k" adds the kernel switch-state lines to the footprint.
 *
 * Metrics, from the core-wide cycle CSR 0xcc0 over the measured loops:
 * whole (fg+bg transaction), fg_work (request body), fg_latency (background
 * yield -> foreground request complete: wakeup, switch, request) and
 * bg_work. Switch overhead = fg_latency - (warm fg_work, from "solo").
 */
#define _GNU_SOURCE
#include <errno.h>
#include <inttypes.h>
#include <sched.h>
#include <linux/futex.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include "resume_workload.h"

#define PR_BP_PREVIEW_ENABLE 0x4250505a
#define PR_BP_REPLAY_FOOTPRINT 0x42505066
#define PR_BP_REPLAY_FP_KERNEL 1UL
#define PR_BP_REPLAY_FP_KSWITCH 2UL  /* kernel adds the whole switch path; n = user lines */
#define PR_BP_REPLAY_FP_KDATA 4UL    /* k47: plus the shared kernel-data slot replayed at FUTEX_WAKE (+kd) */
#define PR_BP_REPLAY_FP_KLEARN 16UL  /* k52: learn the wake syscall's kernel-data misses with the core miss trace (+kl) */
#define PR_BP_FUTEX_HINT 0x42505072  /* k51: futex-lookup objects join the kernel-data slot (+kf) */
#define PR_BP_REPLAY_FP_EARLY 8UL    /* k48: plus the partner's data slot triggered at the waker's FUTEX_WAIT (+ke) */
#define PR_BP_PREVIEW_REPLAY_STATUS 0x4250505d
#define PR_BP_PREVIEW_REPLAY_TRIGGER 0x42505060
#define PR_BP_PHASE 0x42505071  /* kernel switch-in phase stamps (k34) */
#define PR_BP_DRAIN_LIMIT 0x42505074  /* k64: cap the sdrain/wdrain wait (cycles; 0 = until drained) */
static unsigned long drain_limit;
/* BP_MISS_LOG window control (committed HINT andi x0,x0,imm; a no-op on
 * images without the log): 0x7f0 arm, 0x7f1 disarm, 0x7f5 fg resume,
 * 0x7f7 bg yield. One window per cell run: armed when the foreground yields
 * in round warmup+loops-2, disarmed after its next request. */
#define ML_HINT(imm) __asm__ volatile("andi x0, x0, " #imm ::: "memory")
#define FP_MAX_LINES 256u
#define FP_KERNEL_LINES 12u
#define FP_STACK_LINES 4u

static void fail(const char *m) { perror(m); exit(1); }
static uint64_t cycle(void)
{
	uint64_t v;
	__asm__ volatile("csrr %0, 0xcc0" : "=r"(v) : : "memory");
	return v;
}

/* CSR 0x805 (user-readable custom CSR): 14-bit free-running counters of L1 I
 * misses [34:21], L1 D misses [48:35] and L2 demand fills [62:49]. */
static uint64_t misses(void)
{
	uint64_t v;
	__asm__ volatile("csrr %0, 0x805" : "=r"(v) : : "memory");
	return v;
}
struct mc { uint64_t i, d, l2, dn; };
static void mc_add(struct mc *m, uint64_t a, uint64_t b)
{
	m->dn += ((b >> 8) - (a >> 8)) & 0x1fff;  /* replay reads the dirty filter sent through the L2 */
	m->i += ((b >> 21) - (a >> 21)) & 0x3fff;
	m->d += ((b >> 35) - (a >> 35)) & 0x3fff;
	m->l2 += ((b >> 49) - (a >> 49)) & 0x3fff;
}

struct shared {
	_Atomic uint32_t turn;
	uint32_t pad;
	volatile uint64_t bg_yield;
	volatile uint64_t bg_yield_miss;	/* misses() when the background yields */
	volatile uint64_t fg_yield;		/* cycle()/misses() when the foreground yields */
	volatile uint64_t fg_yield_miss;
	volatile uint64_t bg_latency;		/* symmetric: background wake-to-done total */
	volatile uint64_t bg_lat_i, bg_lat_d, bg_lat_l2, bg_lat_dn;
	volatile uint64_t bg_thrash;		/* "+th": background thrash cycles (measured rounds) */
};
/* "+pipe": hand the turn over with a blocking pipe read/write instead of a
 * futex (generality check: the kernel's code trigger is futex-only, so this
 * handoff gets data replay at the switch but cold kernel code). One pipe per
 * turn value; a stale byte only makes one wait re-check the turn. */
/* "+yield" (use_pipe == 2): the waiter loops on sched_yield() and the sender
 * only stores the turn, so every switch is a yield with no futex and no wakeup. */
static int use_pipe, turn_pipe[4][2];
static void wait_turn(struct shared *s, unsigned want)
{
	if (use_pipe == 2) {
		while (atomic_load_explicit(&s->turn, memory_order_acquire) != want) sched_yield();
		return;
	}
	if (use_pipe) {
		char b;
		while (atomic_load_explicit(&s->turn, memory_order_acquire) != want)
			if (read(turn_pipe[want][0], &b, 1) < 0 && errno != EINTR) fail("pipe wait");
		return;
	}
	for (;;) {
		uint32_t o = atomic_load_explicit(&s->turn, memory_order_acquire);
		if (o == want) return;
		if (syscall(SYS_futex, (uint32_t *)&s->turn, FUTEX_WAIT, o, NULL, NULL, 0)
		    && errno != EAGAIN && errno != EINTR) fail("futex wait");
	}
}
static void send_turn(struct shared *s, unsigned v)
{
	atomic_store_explicit(&s->turn, v, memory_order_release);
	if (use_pipe == 2) return;
	if (use_pipe) { char b = 0; if (write(turn_pipe[v][1], &b, 1) != 1) fail("pipe wake"); return; }
	if (syscall(SYS_futex, (uint32_t *)&s->turn, FUTEX_WAKE, 1, NULL, NULL, 0) < 0) fail("futex wake");
}

/* Footprint order follows first use after the wake: handoff page, stack,
 * then the request's buffer. Returns the number of user lines. */
static unsigned build_footprint(unsigned long *lines, unsigned cap, const struct shared *s,
				const struct resume_workload *w)
{
	unsigned n = 0;
	unsigned long sp = (unsigned long)__builtin_frame_address(0) & ~63UL;
	lines[n++] = (unsigned long)s;
	for (unsigned i = 0; i < FP_STACK_LINES && n < cap; ++i)
		lines[n++] = sp - i * 64;
	for (size_t off = 0; off < w->bytes && n < cap; off += 64)
		lines[n++] = (unsigned long)(w->data + off);
	return n;
}

/* Foreground switch-in phases, from kernel stamps paired with user stamps:
 * 0 bg yield -> fg wakeup done (bg futex wake), 1 -> context_switch to fg
 * (rest of bg turn and its block), 2 -> before __switch_to (mm switch,
 * replay trigger/drain), 3 -> fg back in user code. */
#define NPH 4
struct bp_phase_rec { unsigned long c[3], m[3], st[2]; };  /* st: replay status after drain, at fg leave (k37) */
#define RP_BUSY(st) (((st) & (0xfUL | (7UL << 60))) != 0)
#ifndef PR_BP_PREVIEW_GET_COUNT
#define PR_BP_PREVIEW_GET_COUNT 0x42505057
#endif
struct result { uint64_t hooks, vcsw, ivcsw; uint64_t whole, fg_work, fg_latency, bg_work, bg_latency; struct mc work, lat, bg_lat;
		uint64_t ph_c[NPH], ph_n, ph_recs, busy_drain, busy_leave; struct mc ph_m[NPH];
		uint64_t thrash; };

/* "+th<KiB>": every process, after its request and before it yields, reads
 * one word per line of a private <KiB> array and runs the 64 KiB code sled,
 * so L1 I/D and L2 hold none of the other side's (or the kernel's) lines at
 * a switch: any hit after the switch comes from replay. Thrash cycles are
 * timed outside the request and reported as thrash= (whole includes them). */
static unsigned thrash_kib;
/* "+fp<N>": cap the registered footprint at N lines (isolation: mode on, little to replay). */
static unsigned fp_cap;
/* "+fpx": the fg registers the footprint of a decoy workload it never runs
 * (replayed lines are never hit: isolates replay-protect pinning). */
static int fp_decoy;
static void (*icode_sled)(void);
static volatile uint64_t *thrash_buf(void)
{
	size_t sz = (size_t)thrash_kib << 10;
	uint64_t *b = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (b == MAP_FAILED) fail("thrash mmap");
	for (size_t i = 0; i < sz / 8; ++i) b[i] = i;  /* real pages, not the shared zero page */
	return b;
}
static uint64_t thrash_run(volatile uint64_t *b)
{
	uint64_t t0 = cycle(), acc = 0;
	for (size_t i = 0; i < ((size_t)thrash_kib << 10) / 8; i += 8) acc += b[i];
	icode_sled();
	__asm__ volatile("" : : "r"(acc));
	return cycle() - t0;
}

/* "+i": the background also executes a 64 KiB straight-line code sled each
 * turn (4-byte nops, no compression), so the L1 I-cache and the L2 lose the
 * foreground's and the kernel's code as well as their data. */
/* icode_sled: built at run time (keeps the ELF small for the console transfer). */
/* CLONE_VM echo partner for the evict policy: arg packs the read and write fds. */
static int echo_child(void *arg)
{
	int rfd = (int)((intptr_t)arg & 0xffff), wfd = (int)((intptr_t)arg >> 16);
	char ch;
	while (read(rfd, &ch, 1) == 1)
		if (write(wfd, &ch, 1) != 1) break;
	return 0;
}

static void icode_build(void)
{
	uint32_t *p = mmap(NULL, 64 * 1024 + 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
			   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED) fail("sled mmap");
	unsigned n = 64 * 1024 / 4;
	for (unsigned i = 0; i < n; ++i) p[i] = 0x00000013u;  /* addi x0, x0, 0 */
	p[n] = 0x00008067u;                                    /* ret */
	__builtin___clear_cache((char *)p, (char *)(p + n + 1));
	icode_sled = (void (*)(void))p;
}
static int icode;
/* "+uc<KiB>": each process also runs its own <KiB> of user code as part of
 * its request (timed in work), like a request handler's code. Built after
 * fork, so each side has private pages. The code is a chain of 64-byte lines
 * in shuffled order, each ending in a jump to the next, so the I-cache's
 * next-line prefetch cannot cover it; the thrash sled evicts it every turn. */
static unsigned ucode_kib;
static uint32_t enc_jal0(long off)
{
	uint32_t u = (uint32_t)off;
	return ((u >> 20 & 1) << 31) | ((u >> 1 & 0x3ff) << 21) | ((u >> 11 & 1) << 20)
	       | ((u >> 12 & 0xff) << 12) | 0x6f;  /* jal x0, off */
}
static void (*ucode_build(unsigned seed))(void)
{
	unsigned nl = ucode_kib * 16, *perm = malloc(nl * sizeof *perm);
	uint32_t *p = mmap(NULL, (size_t)ucode_kib << 10, PROT_READ | PROT_WRITE | PROT_EXEC,
			   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED || !perm) fail("ucode mmap");
	for (unsigned i = 0; i < nl; ++i) perm[i] = i;
	for (unsigned i = nl - 1; i > 0; --i) {  /* Fisher-Yates, LCG */
		seed = seed * 1103515245u + 12345u;
		unsigned j = (seed >> 8) % (i + 1), t = perm[i]; perm[i] = perm[j]; perm[j] = t;
	}
	for (unsigned i = 0; i < nl; ++i) {
		uint32_t *l = p + perm[i] * 16;
		for (unsigned k = 0; k < 15; ++k) l[k] = 0x00000013u;  /* addi x0, x0, 0 */
		l[15] = i + 1 < nl ? enc_jal0(((long)perm[i + 1] - (long)perm[i]) * 64 - 60) : 0x00008067u;
	}
	__builtin___clear_cache((char *)p, (char *)p + ((size_t)ucode_kib << 10));
	void (*entry)(void) = (void (*)(void))(p + perm[0] * 16);
	free(perm);
	return entry;
}
static int share_vm;

/* "base": no replay system calls at all, for images and kernels without
 * the replay interface (equal-area baseline). */
static int no_replay;
#define RPRCTL(...) (no_replay ? 0 : prctl(__VA_ARGS__))

struct bg_args {
	struct shared *s; int *ready; const char *bg_kind; unsigned bg_kib, mode, loops, warmup;
	int sym, kernel_lines;
	struct resume_workload *w_pre;  /* +vm: allocated by the parent (no malloc in the clone) */
};
static int bg_child(void *arg)
{
	struct bg_args *a = arg;
	struct shared *s = a->s; int *ready = a->ready; const char *bg_kind = a->bg_kind;
	unsigned bg_kib = a->bg_kib, mode = a->mode, loops = a->loops, warmup = a->warmup;
	int sym = a->sym, kernel_lines = a->kernel_lines;
	struct resume_workload w;
	uint64_t sum = 0, bg = 0;
	char token = 0;
	struct mc blat = {0};
	uint64_t blatency = 0;
	if (RPRCTL(PR_BP_PREVIEW_ENABLE, 0UL, 0UL, 0UL, 0UL)) fail("bg preview off");
	if (a->w_pre) w = *a->w_pre;
	else if (resume_workload_init(&w, bg_kind, bg_kib, 0x3c)) fail("bg alloc");
	volatile uint64_t *thb = thrash_kib ? thrash_buf() : NULL;
	uint64_t bth = 0;
	void (*uc)(void) = ucode_kib ? ucode_build(0x3c3c) : NULL;
	if (sym && mode) {
		/* Symmetric: the background replays its own footprint (slot 1). */
		unsigned long bl[FP_MAX_LINES];
		unsigned bcap = FP_MAX_LINES - (kernel_lines == 1 ? FP_KERNEL_LINES : 0);
		if (fp_cap && fp_cap < bcap) bcap = fp_cap;
		unsigned bn = build_footprint(bl, bcap, s, &w);
		unsigned btot = bn + (kernel_lines == 1 ? FP_KERNEL_LINES : 0);
		if (RPRCTL(PR_BP_REPLAY_FOOTPRINT, 1UL, (unsigned long)bl, (unsigned long)btot,
			  (kernel_lines == 1 ? PR_BP_REPLAY_FP_KERNEL : kernel_lines == 2 ? PR_BP_REPLAY_FP_KSWITCH : kernel_lines == 3 || kernel_lines == 5 ? (PR_BP_REPLAY_FP_KSWITCH | PR_BP_REPLAY_FP_KDATA) : kernel_lines == 6 ? (PR_BP_REPLAY_FP_KSWITCH | PR_BP_REPLAY_FP_KDATA | PR_BP_REPLAY_FP_KLEARN) : kernel_lines == 7 ? (PR_BP_REPLAY_FP_KSWITCH | PR_BP_REPLAY_FP_KDATA | PR_BP_REPLAY_FP_KLEARN | PR_BP_REPLAY_FP_EARLY) : kernel_lines == 4 ? (PR_BP_REPLAY_FP_KSWITCH | PR_BP_REPLAY_FP_KDATA | PR_BP_REPLAY_FP_EARLY) : 0UL)))
			fail("bg replay footprint");
		if (kernel_lines == 5) prctl(PR_BP_FUTEX_HINT, (unsigned long)&s->turn, 0UL, 0UL, 0UL);
		if (RPRCTL(PR_BP_PREVIEW_ENABLE, (unsigned long)mode, 0UL, 0UL, 0UL)) fail("bg replay mode");
	}
	close(ready[0]);
	if (write(ready[1], &token, 1) != 1) fail("ready");
	for (unsigned n = 0; n < warmup + loops; ++n) {
		wait_turn(s, 1);
		uint64_t t0 = cycle();
		sum += resume_workload_run(&w);
		if (uc) uc();
		if (icode) icode_sled();
		uint64_t t1 = cycle();
		uint64_t m1 = misses();
		if (n >= warmup) {
			bg += t1 - t0;
			blatency += t1 - s->fg_yield;
			mc_add(&blat, s->fg_yield_miss, m1);
		}
		if (thb) {
			/* The miss log window (fg arms in round warmup+loops-2) must not
			 * hold the thrash itself (~5k misses > the 4096-entry ring). */
			int logged = n == warmup + loops - 2;
			if (logged) ML_HINT(0x7f1);
			uint64_t c = thrash_run(thb); if (n >= warmup) bth += c;
			if (logged) ML_HINT(0x7f0);
		}
		ML_HINT(0x7f7);
		s->bg_yield_miss = misses();
		s->bg_yield = cycle();
		send_turn(s, 0);
	}
	if (sym && mode && RPRCTL(PR_BP_PREVIEW_ENABLE, 0UL, 0UL, 0UL, 0UL)) fail("bg replay off");
	wait_turn(s, 2);
	s->bg_latency = blatency;
	s->bg_lat_i = blat.i; s->bg_lat_d = blat.d; s->bg_lat_l2 = blat.l2; s->bg_lat_dn = blat.dn;
	s->bg_thrash = bth;
	if (!resume_workload_check_total(&w, sum)) { errno = EIO; fail("bg checksum"); }
	s->bg_yield = bg;
	atomic_store_explicit(&s->turn, 3, memory_order_release);
	_exit(0);
}

static struct result run_cell(unsigned loops, unsigned warmup, unsigned fg_kib, unsigned bg_kib,
			      const char *fg_kind, const char *bg_kind, unsigned mode, int kernel_lines,
			      int sym, unsigned *fp_lines)
{
	struct result r = {0};
	struct shared *s = mmap(NULL, sizeof(*s), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (s == MAP_FAILED) fail("mmap");
	atomic_init(&s->turn, 0);
	int ready[2];
	if (pipe(ready)) fail("pipe");
	if (use_pipe == 1) for (int i = 0; i < 4; ++i) if (pipe(turn_pipe[i])) fail("turn pipe");
	struct bg_args ba = { s, ready, bg_kind, bg_kib, mode, loops, warmup, sym, kernel_lines, NULL };
	static struct resume_workload bg_pre;
	if (share_vm) {
		if (resume_workload_init(&bg_pre, bg_kind, bg_kib, 0x3c)) fail("bg alloc");
		ba.w_pre = &bg_pre;
	}
	pid_t child;
	if (share_vm) {
		/* "+vm": same address space, so the handoff has no satp switch or
		 * TLB flush; everything else (futex wake/wait, scheduler) is equal. */
		static char bg_stack[256 * 1024] __attribute__((aligned(16)));
		child = clone(bg_child, bg_stack + sizeof(bg_stack), CLONE_VM | SIGCHLD, &ba);
	} else {
		child = fork();
		if (!child) bg_child(&ba);
	}
	if (child < 0) fail("fork");

	/* Foreground: register after fork so the slot and pins belong to it. */
	struct resume_workload w;
	uint64_t sum = 0, begin = 0;
	char token;
	if (resume_workload_init(&w, fg_kind, fg_kib, 0xc3)) fail("fg alloc");
	volatile uint64_t *thb = thrash_kib ? thrash_buf() : NULL;
	void (*uc)(void) = ucode_kib ? ucode_build(0xc3c3) : NULL;
	unsigned long lines[FP_MAX_LINES];
	unsigned cap = FP_MAX_LINES - (kernel_lines == 1 ? FP_KERNEL_LINES : 0);
	if (fp_cap && fp_cap < cap) cap = fp_cap;
	static struct resume_workload decoy;
	if (fp_decoy && resume_workload_init(&decoy, fg_kind, fg_kib, 0x99)) fail("decoy alloc");
	unsigned n_user = build_footprint(lines, cap, s, fp_decoy ? &decoy : &w);
	unsigned total = n_user + (kernel_lines == 1 ? FP_KERNEL_LINES : 0);
	if (RPRCTL(PR_BP_REPLAY_FOOTPRINT, 0UL, (unsigned long)lines, (unsigned long)total,
		  (kernel_lines == 1 ? PR_BP_REPLAY_FP_KERNEL : kernel_lines == 2 ? PR_BP_REPLAY_FP_KSWITCH : kernel_lines == 3 || kernel_lines == 5 ? (PR_BP_REPLAY_FP_KSWITCH | PR_BP_REPLAY_FP_KDATA) : kernel_lines == 6 ? (PR_BP_REPLAY_FP_KSWITCH | PR_BP_REPLAY_FP_KDATA | PR_BP_REPLAY_FP_KLEARN) : kernel_lines == 7 ? (PR_BP_REPLAY_FP_KSWITCH | PR_BP_REPLAY_FP_KDATA | PR_BP_REPLAY_FP_KLEARN | PR_BP_REPLAY_FP_EARLY) : kernel_lines == 4 ? (PR_BP_REPLAY_FP_KSWITCH | PR_BP_REPLAY_FP_KDATA | PR_BP_REPLAY_FP_EARLY) : 0UL)))
		fail("replay footprint");
	if (kernel_lines == 5) prctl(PR_BP_FUTEX_HINT, (unsigned long)&s->turn, 0UL, 0UL, 0UL);
	if (RPRCTL(PR_BP_PREVIEW_ENABLE, (unsigned long)mode, 0UL, 0UL, 0UL)) fail("replay mode");
	*fp_lines = total;
	close(ready[1]);
	if (read(ready[0], &token, 1) != 1) fail("ready read");
	close(ready[0]);
	static uint64_t u0c[1024], u0m[1024], u4c[1024], u4m[1024];
	unsigned nu = 0;
	int phase_ok = prctl(PR_BP_PHASE, 0UL, 0UL, 0UL, 0UL) == 0;
	s->bg_yield_miss = misses();
	s->bg_yield = cycle();
	long hk0 = 0; struct rusage ru0 = {0}, ru1;
	for (unsigned n = 0; n < warmup + loops; ++n) {
		if (n == warmup) { begin = cycle(); hk0 = RPRCTL(PR_BP_PREVIEW_GET_COUNT, 0UL, 0UL, 0UL, 0UL); getrusage(RUSAGE_SELF, &ru0); }
		uint64_t woke = s->bg_yield, woke_m = s->bg_yield_miss;
		ML_HINT(0x7f5);
		uint64_t m0 = misses();
		uint64_t t0 = cycle();
		sum += resume_workload_run(&w);
		if (uc) uc();
		uint64_t t1 = cycle();
		uint64_t m1 = misses();
		if (n == warmup + loops - 1) ML_HINT(0x7f1);
		if (n >= warmup) {
			r.fg_work += t1 - t0; r.fg_latency += t1 - woke;
			mc_add(&r.work, m0, m1); mc_add(&r.lat, woke_m, m1);
			if (nu < 1024) { u0c[nu] = woke; u0m[nu] = woke_m; u4c[nu] = t0; u4m[nu] = m0; ++nu; }
		}
		if (thb) { uint64_t c = thrash_run(thb); if (n >= warmup) r.thrash += c; }
		if (n == warmup + loops - 2) ML_HINT(0x7f0);
		s->fg_yield_miss = misses();
		s->fg_yield = cycle();
		send_turn(s, 1);
		wait_turn(s, 0);
	}
	r.whole = cycle() - begin;
	/* Replay triggers and context switches of the fg over the measured rounds:
	 * one trigger and one voluntary switch per round is the intended handoff. */
	r.hooks = (uint64_t)(RPRCTL(PR_BP_PREVIEW_GET_COUNT, 0UL, 0UL, 0UL, 0UL) - hk0);
	getrusage(RUSAGE_SELF, &ru1);
	r.vcsw = (uint64_t)(ru1.ru_nvcsw - ru0.ru_nvcsw); r.ivcsw = (uint64_t)(ru1.ru_nivcsw - ru0.ru_nivcsw);
	if (phase_ok) {
		static struct bp_phase_rec rec[512];
		long nr = prctl(PR_BP_PHASE, (unsigned long)rec, 512UL, 0UL, 0UL);
		r.ph_recs = nr > 0 ? (uint64_t)nr : 0;
		for (unsigned u = 0, k = 0; u < nu && nr > 0; ++u) {
			while (k < (unsigned)nr && rec[k].c[0] < u0c[u]) ++k;
			if (k >= (unsigned)nr) break;
			struct bp_phase_rec *q = &rec[k];
			if (!(q->c[0] <= q->c[1] && q->c[1] <= q->c[2] && q->c[2] <= u4c[u])) continue;
			uint64_t c[5] = {u0c[u], q->c[0], q->c[1], q->c[2], u4c[u]};
			uint64_t m[5] = {u0m[u], q->m[0], q->m[1], q->m[2], u4m[u]};
			for (int i = 0; i < NPH; ++i) { r.ph_c[i] += c[i + 1] - c[i]; mc_add(&r.ph_m[i], m[i], m[i + 1]); }
			r.busy_drain += RP_BUSY(q->st[0]); r.busy_leave += RP_BUSY(q->st[1]);
			++r.ph_n; ++k;
		}
	}
	/* Disable before teardown; the next cell re-registers (and the kernel
	 * drains queued replay before unpinning the old footprint). */
	if (RPRCTL(PR_BP_PREVIEW_ENABLE, 0UL, 0UL, 0UL, 0UL)) fail("replay off");
	send_turn(s, 2);
	while (atomic_load_explicit(&s->turn, memory_order_acquire) != 3) sched_yield();
	r.bg_work = s->bg_yield;
	r.thrash += s->bg_thrash;
	r.bg_latency = s->bg_latency;
	r.bg_lat.i = s->bg_lat_i; r.bg_lat.d = s->bg_lat_d; r.bg_lat.l2 = s->bg_lat_l2; r.bg_lat.dn = s->bg_lat_dn;
	int st;
	if (waitpid(child, &st, 0) != child || !WIFEXITED(st) || WEXITSTATUS(st)) { errno = ECHILD; fail("child"); }
	if (use_pipe == 1) for (int i = 0; i < 4; ++i) { close(turn_pipe[i][0]); close(turn_pipe[i][1]); }
	if (!resume_workload_check_total(&w, sum)) { errno = EIO; fail("fg checksum"); }
	resume_workload_free(&w);
	munmap(s, sizeof(*s));
	return r;
}

int main(int argc, char **argv)
{
	if (argc != 9) {
		fprintf(stderr, "usage: %s loops repeats warmup fg_kib bg_kib fg_kind bg_kind "
				"solo|off|wake|switch[+k][+sym]\n", argv[0]);
		return 2;
	}
	unsigned loops = strtoul(argv[1], 0, 0), repeats = strtoul(argv[2], 0, 0);
	unsigned warmup = strtoul(argv[3], 0, 0), fg_kib = strtoul(argv[4], 0, 0);
	unsigned bg_kib = strtoul(argv[5], 0, 0);
	const char *fg_kind = argv[6], *bg_kind = argv[7];
	char policy[64];
	if (strlen(argv[8]) >= sizeof(policy)) { fputs("policy too long\n", stderr); return 2; }
	strcpy(policy, argv[8]);
	int kernel_lines = 0, sym = 0;
	size_t plen = strlen(policy);
	{ char *t = strstr(policy, "+fpx"); if (t) { fp_decoy = 1; memmove(t, t + 4, strlen(t + 4) + 1); plen = strlen(policy); } }
	{ char *t = strstr(policy, "+fp"); if (t) { fp_cap = strtoul(t + 3, 0, 0); memmove(t, t + 3 + strspn(t + 3, "0123456789"), strlen(t + 3 + strspn(t + 3, "0123456789")) + 1); plen = strlen(policy); } }
	/* +dl<N> (k64): bound the kernel's sdrain/wdrain wait to N cycles; set
	 * for every case, so a case without it restores the unbounded wait. */
	{ unsigned long dl = 0; char *t = strstr(policy, "+dl"); if (t) { dl = strtoul(t + 3, 0, 0); memmove(t, t + 3 + strspn(t + 3, "0123456789"), strlen(t + 3 + strspn(t + 3, "0123456789")) + 1); plen = strlen(policy); }
	  drain_limit = dl;
	  if (prctl(PR_BP_DRAIN_LIMIT, dl, 0UL, 0UL, 0UL) == 0 && dl) printf("REPLAYFP_DRAIN_LIMIT %lu\n", dl); }
	{ char *t = strstr(policy, "+uc"); if (t) { ucode_kib = strtoul(t + 3, 0, 0); memmove(t, t + 3 + strspn(t + 3, "0123456789"), strlen(t + 3 + strspn(t + 3, "0123456789")) + 1); plen = strlen(policy); } }
	{ char *t = strstr(policy, "+th"); if (t) { thrash_kib = strtoul(t + 3, 0, 0); *t = 0; plen = strlen(policy); icode_build(); } }
	if (plen > 3 && !strcmp(policy + plen - 3, "+vm")) { policy[plen - 3] = 0; share_vm = 1; plen -= 3; }
	if (plen > 2 && !strcmp(policy + plen - 2, "+i")) { policy[plen - 2] = 0; icode = 1; plen -= 2; icode_build(); }
	if (plen > 5 && !strcmp(policy + plen - 5, "+pipe")) { policy[plen - 5] = 0; use_pipe = 1; plen -= 5; }
	if (plen > 6 && !strcmp(policy + plen - 6, "+yield")) { policy[plen - 6] = 0; use_pipe = 2; plen -= 6; }
	if (plen > 4 && !strcmp(policy + plen - 4, "+sym")) { policy[plen - 4] = 0; sym = 1; plen -= 4; }
	if (plen > 3 && !strcmp(policy + plen - 3, "+kx")) { policy[plen - 3] = 0; kernel_lines = 7; plen -= 3; }  /* k54: +kl plus early partner data */
	if (plen > 3 && !strcmp(policy + plen - 3, "+kl")) { policy[plen - 3] = 0; kernel_lines = 6; plen -= 3; }
	if (plen > 3 && !strcmp(policy + plen - 3, "+kf")) { policy[plen - 3] = 0; kernel_lines = 5; plen -= 3; }
	if (plen > 3 && !strcmp(policy + plen - 3, "+ke")) { policy[plen - 3] = 0; kernel_lines = 4; plen -= 3; }
	if (plen > 3 && !strcmp(policy + plen - 3, "+kd")) { policy[plen - 3] = 0; kernel_lines = 3; plen -= 3; }
	if (plen > 3 && !strcmp(policy + plen - 3, "+ks")) { policy[plen - 3] = 0; kernel_lines = 2; plen -= 3; }
	if (plen > 2 && !strcmp(policy + plen - 2, "+k")) { policy[plen - 2] = 0; kernel_lines = 1; }

	if (!strcmp(policy, "solo")) {
		/* Warm reference: the same request run back to back, no handoff. */
		struct resume_workload w;
		uint64_t sum = 0;
		if (resume_workload_init(&w, fg_kind, fg_kib, 0xc3)) fail("fg alloc");
		for (unsigned rep = 0; rep < repeats; ++rep) {
			uint64_t tot = 0;
			struct mc sm = {0};
			for (unsigned n = 0; n < warmup + loops; ++n) {
				uint64_t m0 = misses(), t0 = cycle();
				sum += resume_workload_run(&w);
				uint64_t t1 = cycle(), m1 = misses();
				if (n >= warmup) { tot += t1 - t0; mc_add(&sm, m0, m1); }
			}
			printf("REPLAYFP_SOLO repeat=%u fg=%s fg_kib=%u per_req=%" PRIu64 " miss_per_req=%" PRIu64 "/%" PRIu64 "/%" PRIu64 "\n",
			       rep, fg_kind, fg_kib, tot / loops, sm.i / loops, sm.d / loops, sm.l2 / loops);
			fflush(stdout);
		}
		if (!resume_workload_check_total(&w, sum)) { errno = EIO; fail("solo checksum"); }
		puts("REPLAYFP_PASS");
		return 0;
	}
	if (!strcmp(policy, "evict")) {
		/* What evicts a warm footprint between requests? Warm the request,
		 * do one thing, then time the request again with miss counts:
		 * 0 nothing, 1 null syscall, 2 sched_yield, 3 20k-cycle user spin,
		 * 4 300k-cycle user spin (crosses a timer tick at HZ=250). */
		struct resume_workload w;
		uint64_t sum = 0;
		if (resume_workload_init(&w, fg_kind, fg_kib, 0xc3)) fail("fg alloc");
		static const char *nm[7] = { "none", "getppid", "yield", "spin20k", "spin300k", "pipe_proc", "pipe_thread" };
		/* 5, 6: a real switch away and back. A partner (a separate process, or
		 * a CLONE_VM thread) blocks on a pipe and echoes one byte. */
		int ping[2][2], pong[2][2];
		static char stk[16384] __attribute__((aligned(16)));
		for (int v = 0; v < 2; ++v) {
			if (pipe(ping[v]) || pipe(pong[v])) fail("evict pipe");
			pid_t c = v == 0 ? fork() : clone(echo_child, stk + sizeof stk, CLONE_VM | SIGCHLD, (void *)(intptr_t)(ping[1][0] | (pong[1][1] << 16)));
			if (c < 0) fail("evict partner");
			if (v == 0 && c == 0) { char ch; while (read(ping[0][0], &ch, 1) == 1) if (write(pong[0][1], &ch, 1) != 1) break; _exit(0); }
		}
		for (unsigned k = 0; k < 7; ++k)
			for (unsigned rep = 0; rep < loops; ++rep) {
				sum += resume_workload_run(&w);
				sum += resume_workload_run(&w);
				if (k == 1) (void)syscall(SYS_getppid);
				else if (k == 2) sched_yield();
				else if (k >= 5) { char ch = 1; int v = k - 5; if (write(ping[v][1], &ch, 1) != 1 || read(pong[v][0], &ch, 1) != 1) fail("evict echo"); }
				else if (k >= 3) { uint64_t s0 = cycle(), d = k == 3 ? 20000 : 300000; while (cycle() - s0 < d) __asm__ volatile(""); }
				uint64_t i0, i1;
				__asm__ volatile("csrr %0, instret" : "=r"(i0) : : "memory");
				uint64_t m0 = misses(), t0 = cycle();
				sum += resume_workload_run(&w);
				uint64_t t1 = cycle(), m1 = misses();
				__asm__ volatile("csrr %0, instret" : "=r"(i1) : : "memory");
				struct mc mm = {0}; mc_add(&mm, m0, m1);
				if (rep >= warmup)
					printf("REPLAYFP_EVICT %s rep=%u cycles=%" PRIu64 " miss=%" PRIu64 "/%" PRIu64 "/%" PRIu64 " instret=%" PRIu64 "\n",
					       nm[k], rep, t1 - t0, mm.i, mm.d, mm.l2, i1 - i0);
			}
		if (!resume_workload_check_total(&w, sum)) { errno = EIO; fail("evict checksum"); }
		puts("REPLAYFP_PASS");
		return 0;
	}
	if (!strcmp(policy, "sticky")) {
		/* Which activity makes L2 dirty-filter rows sticky? Print CSR 0x805
		 * [7:1] sticky rows and [20:8] denied replay reads around each step
		 * (zero on images without BP_L2_FILTER_STATUS). */
		static const char *nm[15] = { "idle1M", "store256k", "amo1k", "lrsc1", "lrsc1k", "getppid2k",
			"yield_fork", "mmap_touch", "fork_wait", "hotline", "fencei", "icode", "big4w", "big4r", "big4w8" };
		size_t bsz = 256u << 10;
		unsigned char *b = mmap(0, bsz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (b == MAP_FAILED) fail("sticky mmap");
		memset(b, 1, bsz);
		for (unsigned rep = 0; rep < loops; ++rep)
			for (unsigned k = 0; k < 15; ++k) {
				uint64_t f0 = misses() & 0x1fffff, t0 = cycle();
				switch (k) {
				case 0: { uint64_t s0 = cycle(); while (cycle() - s0 < 1000000) __asm__ volatile(""); } break;
				case 1: for (int i = 0; i < 4; ++i) memset(b, i + rep, bsz); break;
				case 2: for (size_t o = 0; o < 65536; o += 64) __atomic_fetch_add((uint64_t *)(b + o), 1, __ATOMIC_RELAXED); break;
				case 3: for (int i = 0; i < 10000; ++i) { uint64_t *q = (uint64_t *)b; uint64_t v = *q;
					__atomic_compare_exchange_n(q, &v, v + 1, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); } break;
				case 4: for (size_t o = 0; o < 65536; o += 64) { uint64_t *q = (uint64_t *)(b + o); uint64_t v = *q;
					__atomic_compare_exchange_n(q, &v, v + 1, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); } break;
				case 5: for (int i = 0; i < 2000; ++i) (void)syscall(SYS_getppid); break;
				case 6: { pid_t c = fork(); if (c == 0) { for (int i = 0; i < 100; ++i) sched_yield(); _exit(0); }
					for (int i = 0; i < 100; ++i) { sched_yield(); } waitpid(c, 0, 0); } break;
				case 7: for (int i = 0; i < 4; ++i) { unsigned char *m = mmap(0, 64 << 12, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
					if (m == MAP_FAILED) { fail("mmap"); } for (int pg = 0; pg < 64; ++pg) { m[pg << 12] = 1; } munmap(m, 64 << 12); } break;
				case 8: { pid_t c = fork(); if (c == 0) { b[0]++; _exit(0); } waitpid(c, 0, 0); } break;
				case 9: for (int i = 0; i < 64; ++i) { b[0] = i; for (size_t o = 0; o < bsz; o += 4096) b[o + 64 * (i & 63)] ^= 1; } break;
				case 10: for (int i = 0; i < 16; ++i) __builtin___clear_cache((char *)b, (char *)b + 64); break;
				case 11: icode_build(); break;
				case 12: case 13: case 14: {
					/* One pass over 4 MiB of fresh pages: 12 stores every word (memset),
					 * 13 only reads (pages are faulted and zeroed by the kernel first),
					 * 14 stores one word per line. */
					size_t big = 4u << 20;
					unsigned char *m = mmap(0, big, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0);
					if (m == MAP_FAILED) { fail("big mmap"); }
					uint64_t fp = misses() & 0x1fffff;
					printf("REPLAYFP_STICKY rep=%u %s populate sticky=%" PRIu64 "->%" PRIu64 "\n", rep, nm[k], (f0 >> 1) & 0x7f, (fp >> 1) & 0x7f);
					volatile uint64_t acc = 0;
					if (k == 12) memset(m, 0x5a, big);
					else if (k == 13) { for (size_t o = 0; o < big; o += 64) acc += m[o]; }
					else { for (size_t o = 0; o < big; o += 64) *(volatile uint64_t *)(m + o) = o; }
					munmap(m, big);
				} break;
				}
				uint64_t t1 = cycle(), f1 = misses() & 0x1fffff;
				printf("REPLAYFP_STICKY rep=%u %s cycles=%" PRIu64 " sticky=%" PRIu64 "->%" PRIu64 " ovf=%" PRIu64 " denied+=%" PRIu64 "\n",
				       rep, nm[k], t1 - t0, (f0 >> 1) & 0x7f, (f1 >> 1) & 0x7f, f1 & 1, ((f1 >> 8) - (f0 >> 8)) & 0x1fff);
				fflush(stdout);
			}
		puts("REPLAYFP_PASS");
		return 0;
	}
	if (!strcmp(policy, "sysbench")) {
		/* Warm kernel costs on this core: a null system call and a
		 * sched_yield with nothing else runnable (scheduler entry, no
		 * switch), back to back, each with cycles and L1 I/D, L2 misses. */
		const char *names[2] = { "getppid", "sched_yield" };
		for (unsigned k = 0; k < 2; ++k)
			for (unsigned rep = 0; rep < loops; ++rep) {
				uint64_t m0 = misses(), t0 = cycle();
				if (k == 0) (void)syscall(SYS_getppid); else sched_yield();
				uint64_t t1 = cycle(), m1 = misses();
				struct mc mm = {0}; mc_add(&mm, m0, m1);
				if (rep >= warmup)
					printf("REPLAYFP_SYS %s rep=%u cycles=%" PRIu64 " miss=%" PRIu64 "/%" PRIu64 "/%" PRIu64 "\n",
					       names[k], rep, t1 - t0, mm.i, mm.d, mm.l2);
			}
		puts("REPLAYFP_PASS");
		return 0;
	}
	unsigned long spin = 0;
	if (!strncmp(policy, "probe", 5)) {
		spin = strtoul(policy + 5, 0, 0);
		/* Replay speed without the scheduler: thrash with a bg_kib scan, then
		 * time (a) a cold request, (b) an explicit replay trigger drained to
		 * idle, then the request, and (c) a warm request. Miss deltas from
		 * CSR 0x805 (zero on images without the counters). */
		struct resume_workload w, t;
		uint64_t sum = 0, tsum = 0;
		struct shared *sh = mmap(NULL, sizeof(*sh), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
		if (sh == MAP_FAILED) fail("mmap");
		if (resume_workload_init(&w, fg_kind, fg_kib, 0xc3)) fail("fg alloc");
		if (resume_workload_init(&t, bg_kind, bg_kib, 0x5a)) fail("thrash alloc");
		unsigned long lines[FP_MAX_LINES];
		unsigned n = build_footprint(lines, FP_MAX_LINES, sh, &w);
		if (prctl(PR_BP_REPLAY_FOOTPRINT, 0UL, (unsigned long)lines, (unsigned long)n, 0UL)) fail("replay footprint");
		if (prctl(PR_BP_PREVIEW_ENABLE, 0UL, 0UL, 0UL, 0UL)) fail("replay mode");
		for (unsigned rep = 0; rep < repeats * loops; ++rep) {
			struct mc cold = {0}, rp = {0}, aft = {0}, warm = {0};
			uint64_t m0, m1, t0, t1, t2, t3, polls = 0;
			tsum += resume_workload_run(&t);
			if (icode) icode_sled();
			m0 = misses(); t0 = cycle(); sum += resume_workload_run(&w); t1 = cycle(); m1 = misses();
			mc_add(&cold, m0, m1);
			uint64_t cold_c = t1 - t0;
			tsum += resume_workload_run(&t);
			if (icode) icode_sled();
			unsigned long st_pre = (unsigned long)prctl(PR_BP_PREVIEW_REPLAY_STATUS, 0UL, 0UL, 0UL, 0UL), st_last = 0;
			m0 = misses(); t0 = cycle();
			if (prctl(PR_BP_PREVIEW_REPLAY_TRIGGER, 1UL, 0UL, 0UL, 0UL)) fail("trigger");
			/* probe<N>: spin N cycles in user mode (no memory traffic, no
			 * system calls) before the first status poll. */
			if (spin) { uint64_t s0 = cycle(); while (cycle() - s0 < spin) __asm__ volatile(""); }
			for (;;) {
				long st = prctl(PR_BP_PREVIEW_REPLAY_STATUS, 0UL, 0UL, 0UL, 0UL);
				++polls; st_last = (unsigned long)st;
				/* Bounded: a leaked D-UCE slot keeps bits 62:60 nonzero. */
				if (!(st_last & (0xfUL | (7UL << 60))) || polls >= 400) break;
			}
			t2 = cycle(); m1 = misses(); mc_add(&rp, m0, m1);
			m0 = m1; sum += resume_workload_run(&w); t3 = cycle(); m1 = misses(); mc_add(&aft, m0, m1);
			uint64_t w0 = cycle(), wm0 = misses(); sum += resume_workload_run(&w); uint64_t w1 = cycle(), wm1 = misses();
			mc_add(&warm, wm0, wm1);
			if (rep >= warmup)
				printf("REPLAYFP_PROBE spin=%lu rep=%u lines=%u cold=%" PRIu64 " replay=%" PRIu64 " polls=%" PRIu64
				       " after=%" PRIu64 " warm=%" PRIu64 " cold_m=%" PRIu64 "/%" PRIu64 "/%" PRIu64
				       " replay_m=%" PRIu64 "/%" PRIu64 "/%" PRIu64 " after_m=%" PRIu64 "/%" PRIu64 "/%" PRIu64
				       " warm_m=%" PRIu64 "/%" PRIu64 "/%" PRIu64 " st_pre=%lx st_last=%lx filt=%lx\n",
				       spin, rep, n, cold_c, t2 - t0, polls, t3 - t2, w1 - w0, cold.i, cold.d, cold.l2,
				       rp.i, rp.d, rp.l2, aft.i, aft.d, aft.l2, warm.i, warm.d, warm.l2, st_pre, st_last,
				       (unsigned long)(misses() & 0x1fffffUL));
		}
		if (!resume_workload_check_total(&w, sum) || !resume_workload_check_total(&t, tsum)) { errno = EIO; fail("probe checksum"); }
		puts("REPLAYFP_PASS");
		return 0;
	}
	unsigned mode;
	if (!strcmp(policy, "off")) mode = 0;
	else if (!strcmp(policy, "base")) { mode = 0; no_replay = 1; }
	else if (!strcmp(policy, "wake")) mode = 10;
	else if (!strcmp(policy, "switch")) mode = 16;
	else if (!strcmp(policy, "sdrain")) mode = 17;  /* switch trigger, drain late in the switch */
	else if (!strcmp(policy, "wdrain")) mode = 18;  /* wake trigger, drain late in the switch */
	else if (!strcmp(policy, "dswitch")) mode = 19; /* as switch, data slot only (no kernel code prefix) */
	else if (!strcmp(policy, "dsdrain")) mode = 20; /* as sdrain, data slot only */
	else { fputs("policy must be solo, base, off, wake or switch (optionally +k)\n", stderr); return 2; }

	char dl_tag[40] = "";
	if (drain_limit) snprintf(dl_tag, sizeof dl_tag, "+dl%lu", drain_limit);
	if (use_pipe) strcat(dl_tag, use_pipe == 2 ? "+yield" : "+pipe");
	if (ucode_kib) snprintf(dl_tag + strlen(dl_tag), sizeof dl_tag - strlen(dl_tag), "+uc%u", ucode_kib);
	printf("REPLAYFP_CONFIG loops=%u repeats=%u warmup=%u fg_kib=%u bg_kib=%u fg=%s bg=%s policy=%s%s%s%s thrash_kib=%u fp_cap=%u decoy=%d\n",
	       loops, repeats, warmup, fg_kib, bg_kib, fg_kind, bg_kind, policy, kernel_lines == 7 ? "+kx" : kernel_lines == 6 ? "+kl" : kernel_lines == 5 ? "+kf" : kernel_lines == 4 ? "+ke" : kernel_lines == 3 ? "+kd" : kernel_lines == 2 ? "+ks" : kernel_lines ? "+k" : "", icode ? "+i" : "", dl_tag, thrash_kib, fp_cap, fp_decoy);
	for (unsigned rep = 0; rep < repeats; ++rep) {
		for (unsigned order = 0; order < 2; ++order) {
			unsigned on = (rep + order) & 1;  /* ABBA-style alternation */
			unsigned fp = 0;
			struct result r = run_cell(loops, warmup, fg_kib, bg_kib, fg_kind, bg_kind,
						   on ? mode : 0, kernel_lines, sym, &fp);
			printf("REPLAYFP_RESULT repeat=%u order=%u enabled=%u mode=%u fp_lines=%u whole=%" PRIu64
			       " fg_work=%" PRIu64 " fg_latency=%" PRIu64 " bg_work=%" PRIu64 " bg_latency=%" PRIu64
			       " loops=%u sym=%d work_imiss=%" PRIu64 " work_dmiss=%" PRIu64 " work_l2miss=%" PRIu64
			       " lat_imiss=%" PRIu64 " lat_dmiss=%" PRIu64 " lat_l2miss=%" PRIu64
			       " bglat_imiss=%" PRIu64 " bglat_dmiss=%" PRIu64 " bglat_l2miss=%" PRIu64
			       " lat_denied=%" PRIu64 " bglat_denied=%" PRIu64 " sticky=%" PRIu64 " thrash=%" PRIu64 " hooks=%" PRIu64 " vcsw=%" PRIu64 " ivcsw=%" PRIu64 "\n",
			       rep, order, on, on ? mode : 0, fp, r.whole, r.fg_work, r.fg_latency, r.bg_work,
			       r.bg_latency, loops, sym, r.work.i, r.work.d, r.work.l2, r.lat.i, r.lat.d, r.lat.l2,
			       r.bg_lat.i, r.bg_lat.d, r.bg_lat.l2, r.lat.dn, r.bg_lat.dn, (misses() >> 1) & 0x7f, r.thrash, r.hooks, r.vcsw, r.ivcsw);
			if (r.ph_n) {
				printf("REPLAYFP_PHASE repeat=%u order=%u enabled=%u matched=%" PRIu64 "/%u recs=%" PRIu64,
				       rep, order, on, r.ph_n, loops, r.ph_recs);
				static const char *nm[NPH] = {"wake", "tosw", "sw", "ret"};
				for (int i = 0; i < NPH; ++i)
					printf(" %s=%" PRIu64 "/%" PRIu64 "/%" PRIu64 "/%" PRIu64, nm[i],
					       r.ph_c[i] / r.ph_n, r.ph_m[i].i / r.ph_n, r.ph_m[i].d / r.ph_n, r.ph_m[i].l2 / r.ph_n);
				printf(" work=%" PRIu64 "/%" PRIu64 "/%" PRIu64 "/%" PRIu64 " busy_drain=%" PRIu64 " busy_leave=%" PRIu64 "\n",
				       r.fg_work / loops, r.work.i / loops, r.work.d / loops, r.work.l2 / loops, r.busy_drain, r.busy_leave);
			} else
				printf("REPLAYFP_PHASE repeat=%u order=%u enabled=%u matched=0 recs=%" PRIu64 "\n", rep, order, on, r.ph_recs);
			fflush(stdout);
		}
	}
	puts("REPLAYFP_PASS");
	return 0;
}
