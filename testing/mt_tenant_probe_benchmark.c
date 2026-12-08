/* Memory-level parallelism across isolation boundaries.
 *
 * T tenants each own one private 4 KiB page (bucket chains, queries, results
 * and a small stack) mapped at the same virtual address TENANT_VA in every
 * tenant's own Sv39 address space with its own ASID; the code megapage is
 * shared read/execute and only a small scheduler page is shared read/write.
 * Every tenant issues one request at a time, so overlapping misses requires
 * running different address spaces back to back.
 *
 *   mode 0  hardware: one resident/logical context per tenant; each hints its
 *           next node and hands the core to the next tenant (csrw 0x800).
 *   mode 1  run to completion: isolation without cross-tenant overlap; one
 *           context runs each tenant's queries (hint then consume) in turn.
 *   mode 2  software switch per miss: one context; each tenant hints its next
 *           node and ECALLs a minimal M-mode switch (save/restore registers,
 *           ASID-tagged SATP write without a TLB flush) to the next tenant.
 *           This is a lower bound on any kernel's cross-address-space switch.
 *
 * Simulation needs BP_ASID_WIDTH>=4 (distinct tags per tenant), plus TLB
 * reach for T tenants (BP_DTLB_ELS_4K, BP_ITLB_ELS_2M): BlackParrot has no
 * global-page support, so each tenant holds its own entry for shared code.
 */
#include <stdint.h>
#include <stddef.h>
#include "bp_utils.h"
#include "mt_seed.h"
#include "bp_prefetch.h"
#include "tenant_probe_data.h"

#if BP_NUM_THREADS != 2 || BP_NUM_CONTEXTS != 10
#error "Use NUM_THREADS=2 NUM_CONTEXTS=10"
#endif

#define DRAM_BASE   UINT64_C(0x80000000)
#define SHARED_VA   UINT64_C(0x80200000)
#define TENANT_VA   UINT64_C(0xc0000000)
#define TENANT_SP   (TENANT_VA + 0xff0)
/* Layout staggering: every tenant page holds its hot lines at the same offset,
 * and one L1 D-cache way is exactly 4 KiB, so identical offsets put all tenants
 * in the same sets. Offset each tenant's data by one line and its stack by
 * half a line so hot lines spread across sets. */
#define TENANT_DATA_STRIDE 64
#define TENANT_SP_STRIDE   32
#define TENANT_DATA_VA(t)  (TENANT_VA + (uint64_t)(t) * TENANT_DATA_STRIDE)
#define TENANT_SP_OF(t)    (TENANT_SP - (uint64_t)(t) * TENANT_SP_STRIDE)
#define SHARED_START_SLOT  3
#define SHARED_PRE_ROUNDS_SLOT 4
#define PTE_FLAGS_RX  (PTE_V | PTE_R | PTE_X | PTE_U | PTE_A)
#define PTE_FLAGS_RW  (PTE_V | PTE_R | PTE_W | PTE_U | PTE_A | PTE_D)
#define SATP_SV39   (UINT64_C(8) << 60)
#define ECALL_EXIT 1
#define ECALL_YIELD 2
#define ECALL_TENANT_DONE 3
#define ECALL_WARM_DONE 4

enum { MODE_HW = 0, MODE_RUN_TO_COMPLETION = 1, MODE_SW_SWITCH = 2,
       MODE_HW_SWITCH_ONLY = 3, MODE_HW_SWITCH_ONLY_SAME_AS = 4, MODE_COUNT };

volatile uint64_t benchmark_config __attribute__((section(".data"))) = UINT64_MAX;

static tenant_region_data *const tenant_pa[TENANTS] = {
  &tenant_data_0, &tenant_data_1, &tenant_data_2, &tenant_data_3,
  &tenant_data_4, &tenant_data_5, &tenant_data_6, &tenant_data_7,
};

/* Page tables: one root/mid/leaf per tenant; a shared code mid table maps
 * the image megapage (RX) and the scheduler megapage (RW). */
static uint64_t roots[TENANTS][512] __attribute__((aligned(4096)));
static uint64_t tenant_mid[TENANTS][512] __attribute__((aligned(4096)));
static uint64_t tenant_leaf[TENANTS][512] __attribute__((aligned(4096)));
static uint64_t code_mid[512] __attribute__((aligned(4096)));
uint64_t tenant_satp[TENANTS] __attribute__((used));
static volatile uint64_t shared_page[512] __attribute__((aligned(UINT64_C(0x200000)), section(".tenantshared"), used));

/* Software-switch state (context 0 only). */
typedef struct { uint64_t pc; uint64_t x[32]; } save_area;
static save_area saves[TENANTS] __attribute__((aligned(64)));
static unsigned current_tenant;
static unsigned tenant_done_mask;
static unsigned tenants;
unsigned mode;
static uint64_t start_cycle, end_cycle;
static uint64_t pre_rounds = 1;
uint64_t monitor_stack[512] __attribute__((aligned(64)));
static volatile uint64_t unexpected_mcause, unexpected_mepc;

static inline uint64_t cycles(void)
{
  uint64_t v;
  __asm__ volatile("csrr %0, 0xcc0" : "=r"(v) : : "memory");
  return v;
}

static inline uint64_t pte_for(uint64_t pa, uint64_t flags)
{
  return ((pa >> 12) << 10) | flags;
}

/* ------------------------------------------------------------- U-mode code */

static inline void user_ecall(uint64_t code)
{
  register uint64_t a7 __asm__("a7") = code;
  __asm__ volatile("ecall" : "+r"(a7) : : "memory");
}

/* Runs in U mode inside one tenant's address space. Uses only its private
 * page and the scheduler page; never writes image globals. */
void __attribute__((noinline, noreturn, used, aligned(64)))
tenant_main(uint64_t self, uint64_t run_mode, uint64_t count)
{
  tenant_region_data *r = (tenant_region_data *)TENANT_DATA_VA(self);
  volatile uint64_t *shared = (volatile uint64_t *)SHARED_VA;
  const uint64_t next = self + 1 == count ? 0 : self + 1;
  if (run_mode == MODE_HW || run_mode == MODE_HW_SWITCH_ONLY
      || run_mode == MODE_HW_SWITCH_ONLY_SAME_AS) {
    /* Untimed pre-round: enter every hardware context once so its one-time
     * first entry (cold context state in its ASID) is excluded, as the
     * software modes' warm-up already excludes theirs. Tenant 0 resumes last
     * and stamps the start of the measured region. */
    const uint64_t pre_rounds = shared[SHARED_PRE_ROUNDS_SLOT];
    for (uint64_t i = 0; i < pre_rounds; ++i)
      __asm__ volatile("csrw 0x800, %0" : : "r"(next) : "memory");
    if (self == 0) {
      uint64_t now;
      __asm__ volatile("csrr %0, 0xcc0" : "=r"(now) : : "memory");
      shared[SHARED_START_SLOT] = now;
    }
  }
  if (run_mode == MODE_HW_SWITCH_ONLY || run_mode == MODE_HW_SWITCH_ONLY_SAME_AS) {
    /* Same number of cross-address-space handoffs, no memory accesses. */
    for (unsigned i = 0; i < TENANT_QUERIES * TENANT_CHAIN_LENGTH; ++i)
      __asm__ volatile("csrw 0x800, %0" : : "r"(next) : "memory");
    run_mode = MODE_HW;
    goto finished;
  }
  for (unsigned q = 0; q < TENANT_QUERIES; ++q) {
    const tenant_line *line = &r->pool[r->heads[q]];
    const uint64_t target = r->targets[q];
    uint64_t checksum = 0, steps = 0;
    for (;;) {
      bp_prefetch_r(line);
      if (run_mode == MODE_HW) {
        __asm__ volatile("csrw 0x800, %0" : : "r"(next) : "memory");
      } else if (run_mode == MODE_SW_SWITCH) {
        user_ecall(ECALL_YIELD);
      }
      uint64_t key, link;
      __asm__ volatile("ld %0, 0(%1)" : "=r"(key) : "r"(line) : "memory");
      __asm__ volatile("ld %0, 8(%1)" : "=r"(link) : "r"(line) : "memory");
      checksum += key;
      ++steps;
      if (key == target) break;
      line = &r->pool[(uint32_t)link];
    }
    r->results[2 * q] = checksum;
    r->results[2 * q + 1] = steps;
  }
finished:
  shared[0] = shared[0] + 1;
  if (run_mode == MODE_HW) {
    if (self == 0) {
      while (shared[0] < count)
        __asm__ volatile("csrw 0x800, %0" : : "r"(next) : "memory");
      user_ecall(ECALL_EXIT);
    }
    for (;;)
      __asm__ volatile("csrw 0x800, %0" : : "r"(next) : "memory");
  }
  user_ecall(ECALL_TENANT_DONE);
  for (;;)
    ;
}

/* Warm-up: touch only this tenant's query metadata and the scheduler page,
 * filling its ASID-tagged TLB entries and caching its page-table lines while
 * every chain node stays cold. */
void __attribute__((noinline, noreturn, used, aligned(64)))
tenant_warm(uint64_t self, uint64_t run_mode, uint64_t count)
{
  (void)run_mode; (void)count;
  tenant_region_data *r = (tenant_region_data *)TENANT_DATA_VA(self);
  volatile uint64_t *shared = (volatile uint64_t *)SHARED_VA;
  volatile uint64_t sink = 0;
  for (unsigned q = 0; q < TENANT_QUERIES; ++q)
    sink += r->heads[q] + r->targets[q];
  sink += shared[1];
  r->results[0] = sink;
  user_ecall(ECALL_WARM_DONE);
  for (;;)
    ;
}

/* ------------------------------------------------------------- M-mode code */

static void __attribute__((noreturn, used, noinline)) machine_finish(void)
{
  int pass = unexpected_mcause == 0;
  uint64_t total_checksum = 0;
  for (unsigned t = 0; t < tenants && mode < 3; ++t) {
    tenant_region_data *r = tenant_pa[t];
    for (unsigned q = 0; q < TENANT_QUERIES; ++q) {
      const tenant_line *line = &r->pool[r->heads[q]];
      uint64_t checksum = 0, steps = 0;
      for (;;) {
        checksum += line->key;
        ++steps;
        if (line->key == r->targets[q]) break;
        line = &r->pool[(uint32_t)line->next];
      }
      if (r->results[2 * q] != checksum || r->results[2 * q + 1] != steps)
        pass = 0;
      total_checksum += checksum;
    }
  }
  bp_print_string("Benchmark: TENANT_PROBE mode="); bp_hprint_uint64(mode);
  bp_print_string(" tenants="); bp_hprint_uint64(tenants);
  bp_print_string(" queries_per_tenant="); bp_hprint_uint64(TENANT_QUERIES);
  bp_print_string(" chain="); bp_hprint_uint64(TENANT_CHAIN_LENGTH);
  if (shared_page[SHARED_START_SLOT] != 0) start_cycle = shared_page[SHARED_START_SLOT];
  bp_print_string(" pre_rounds="); bp_hprint_uint64(pre_rounds);
  bp_print_string(" cycles="); bp_hprint_uint64(end_cycle - start_cycle);
  bp_print_string(" checksum="); bp_hprint_uint64(total_checksum);
  bp_print_string("\n");
  if (pass) {
    bp_print_string("[BSG-PASS] isolated tenant probes\n");
    bp_finish(0);
  }
  bp_print_string("[BSG-FAIL] isolated tenant probes mcause/mepc: ");
  bp_hprint_uint64(unexpected_mcause);
  bp_hprint_uint64(unexpected_mepc);
  bp_print_string("\n");
  bp_finish(1);
  for (;;)
    ;
}

static void start_tenant_state(unsigned t)
{
  saves[t] = (save_area){0};
  saves[t].pc = (uint64_t)tenant_main;
  saves[t].x[2] = TENANT_SP_OF(t);
  uint64_t gp_value;
  __asm__ volatile("mv %0, gp" : "=r"(gp_value));
  saves[t].x[3] = gp_value;
  saves[t].x[10] = t;
  saves[t].x[11] = mode;
  saves[t].x[12] = tenants;
}

static unsigned next_live(unsigned from)
{
  for (unsigned i = 1; i <= tenants; ++i) {
    unsigned t = (from + i) % tenants;
    if (!(tenant_done_mask & (1u << t))) return t;
  }
  return from;
}

/* Called from the trap stub with the current tenant's saved registers.
 * Returns the save area to resume. */
save_area *__attribute__((used)) trap_c(save_area *s)
{
  uint64_t cause;
  __asm__ volatile("csrr %0, mcause" : "=r"(cause));
  if (cause != 8) {
    unexpected_mcause = cause;
    unexpected_mepc = s->pc;
    end_cycle = cycles();
    machine_finish();
  }
  s->pc += 4;
  const uint64_t code = s->x[17];
  if (code == ECALL_WARM_DONE) {
    if (current_tenant + 1 < tenants) {
      current_tenant++;
      saves[current_tenant].pc = (uint64_t)tenant_warm;
      saves[current_tenant].x[2] = TENANT_SP_OF(current_tenant);
      saves[current_tenant].x[10] = current_tenant;
    } else {
      /* All tenants warm: start the timed run from fresh tenant state. */
      for (unsigned t = 0; t < tenants; ++t) start_tenant_state(t);
      current_tenant = 0;
      start_cycle = cycles();
    }
    __asm__ volatile("csrw satp, %0" : : "r"(tenant_satp[current_tenant]) : "memory");
    return &saves[current_tenant];
  }
  if (code == ECALL_EXIT) {
    end_cycle = cycles();
    machine_finish();
  }
  if (code == ECALL_TENANT_DONE) {
    tenant_done_mask |= 1u << current_tenant;
    if (tenant_done_mask == (1u << tenants) - 1) {
      end_cycle = cycles();
      machine_finish();
    }
  }
  /* YIELD or TENANT_DONE: switch address spaces without a TLB flush; the
   * ASID tags keep each tenant's translations distinct. */
  current_tenant = next_live(current_tenant);
  __asm__ volatile("csrw satp, %0" : : "r"(tenant_satp[current_tenant]) : "memory");
  return &saves[current_tenant];
}

/* Minimal software switch: save all integer registers to the current save
 * area (mscratch), run trap_c on the monitor stack, restore the returned one. */
void __attribute__((naked, aligned(4), used)) trap_entry(void)
{
  __asm__ volatile(
    ".option push\n.option norvc\n"
    "csrrw t6, mscratch, t6\n"
    "sd x1, 16(t6)\nsd x2, 24(t6)\nsd x3, 32(t6)\nsd x4, 40(t6)\n"
    "sd x5, 48(t6)\nsd x6, 56(t6)\nsd x7, 64(t6)\nsd x8, 72(t6)\n"
    "sd x9, 80(t6)\nsd x10, 88(t6)\nsd x11, 96(t6)\nsd x12, 104(t6)\n"
    "sd x13, 112(t6)\nsd x14, 120(t6)\nsd x15, 128(t6)\nsd x16, 136(t6)\n"
    "sd x17, 144(t6)\nsd x18, 152(t6)\nsd x19, 160(t6)\nsd x20, 168(t6)\n"
    "sd x21, 176(t6)\nsd x22, 184(t6)\nsd x23, 192(t6)\nsd x24, 200(t6)\n"
    "sd x25, 208(t6)\nsd x26, 216(t6)\nsd x27, 224(t6)\nsd x28, 232(t6)\n"
    "sd x29, 240(t6)\nsd x30, 248(t6)\n"
    "csrr t5, mscratch\nsd t5, 256(t6)\n"
    "csrr t5, mepc\nsd t5, 0(t6)\n"
    "la sp, monitor_stack + 4096\n"
    "mv a0, t6\n"
    "call trap_c\n"
    "mv t6, a0\n"
    "csrw mscratch, t6\n"
    "ld t5, 0(t6)\ncsrw mepc, t5\n"
    "ld x1, 16(t6)\nld x2, 24(t6)\nld x3, 32(t6)\nld x4, 40(t6)\n"
    "ld x5, 48(t6)\nld x6, 56(t6)\nld x7, 64(t6)\nld x8, 72(t6)\n"
    "ld x9, 80(t6)\nld x10, 88(t6)\nld x11, 96(t6)\nld x12, 104(t6)\n"
    "ld x13, 112(t6)\nld x14, 120(t6)\nld x15, 128(t6)\nld x16, 136(t6)\n"
    "ld x17, 144(t6)\nld x18, 152(t6)\nld x19, 160(t6)\nld x20, 168(t6)\n"
    "ld x21, 176(t6)\nld x22, 184(t6)\nld x23, 192(t6)\nld x24, 200(t6)\n"
    "ld x25, 208(t6)\nld x26, 216(t6)\nld x27, 224(t6)\nld x28, 232(t6)\n"
    "ld x29, 240(t6)\nld x30, 248(t6)\n"
    "ld t6, 256(t6)\n"
    "mret\n"
    ".option pop\n");
}

/* Hardware mode: a freshly started logical context begins here in M mode
 * (bare) with a0 = tenant id, enters its tenant's address space in U mode. */
void __attribute__((naked, aligned(64), used)) tenant_boot(void)
{
  __asm__ volatile(
    ".option push\n.option norvc\n"
    "la t0, tenant_satp\nslli t1, a0, 3\nadd t0, t0, t1\nld t1, 0(t0)\n"
    "csrw satp, t1\n"
    "la t0, trap_entry\ncsrw mtvec, t0\n"
    "la t0, tenant_main\ncsrw mepc, t0\n"
    "csrr t0, mstatus\nli t1, 0x1800\nnot t1, t1\nand t0, t0, t1\ncsrw mstatus, t0\n"
    "li sp, 0xc0000ff0\nslli t1, a0, 5\nsub sp, sp, t1\n"
    "la t0, mode\nlwu a1, 0(t0)\n"
    "mret\n"
    ".option pop\n");
}

static void build_page_tables(void)
{
  /* Image megapage (RX) and scheduler megapage (RW), shared by all tenants. */
  code_mid[0] = pte_for(DRAM_BASE, PTE_FLAGS_RX);
  code_mid[1] = pte_for((uint64_t)shared_page, PTE_FLAGS_RW);
  for (unsigned t = 0; t < TENANTS; ++t) {
    roots[t][2] = pte_for((uint64_t)code_mid, PTE_V);
    roots[t][3] = pte_for((uint64_t)tenant_mid[t], PTE_V);
    tenant_mid[t][0] = pte_for((uint64_t)tenant_leaf[t], PTE_V);
    tenant_leaf[t][0] = pte_for((uint64_t)tenant_pa[t] & ~UINT64_C(0xfff), PTE_FLAGS_RW);
    tenant_satp[t] = SATP_SV39 | ((uint64_t)(t + 1) << 44) | ((uint64_t)roots[t] >> 12);
  }
}

int main(void)
{
  uint64_t config = benchmark_config;
  mode = config & 0xff;
  tenants = (config >> 8) & 0xff;
  /* Untimed hardware pre-rounds before the timer starts (default 1). Each
   * context's first resume after its boot round still pays a one-time cold
   * cost; a second round excludes it to measure the steady state. */
  pre_rounds = (config >> 16) & 0xff;
  if (pre_rounds == 0) pre_rounds = 1;
  if (mode >= MODE_COUNT || tenants < 2 || tenants > TENANTS) {
    bp_print_string("[BSG-FAIL] tenant probe config invalid\n");
    bp_finish(1);
  }
#ifndef BP_FPGA_PROGRAM
  __asm__ volatile(
    "csrr t0, dcsr\n\tori t0, t0, 3\n\tcsrw dcsr, t0\n\t"
    "la t0, 1f\n\tcsrw dpc, t0\n\tdret\n\t1:"
    : : : "t0", "memory");
#endif
  /* The image megapage must not reach the tenants' private pages. */
  if ((uint64_t)tenant_pa[0] < DRAM_BASE + UINT64_C(0x400000)
      || ((uint64_t)shared_page & UINT64_C(0x1fffff)) != 0) {
    bp_print_string("[BSG-FAIL] tenant probe link layout\n");
    bp_finish(1);
  }
  build_page_tables();
  shared_page[0] = 0;
  shared_page[SHARED_START_SLOT] = 0;
  shared_page[SHARED_PRE_ROUNDS_SLOT] = pre_rounds;
  __asm__ volatile("csrw medeleg, zero\ncsrw mideleg, zero\nfence rw, rw\nsfence.vma" ::: "memory");
  __asm__ volatile("csrw mtvec, %0" : : "r"((uint64_t)trap_entry) : "memory");
  for (unsigned t = 0; t < tenants; ++t) start_tenant_state(t);

  if (mode == MODE_HW_SWITCH_ONLY_SAME_AS) {
    /* Diagnostic: every tenant context runs in tenant 0's address space. */
    for (unsigned t = 1; t < tenants; ++t) tenant_satp[t] = tenant_satp[0];
  }
  if (mode == MODE_HW || mode == MODE_HW_SWITCH_ONLY || mode == MODE_HW_SWITCH_ONLY_SAME_AS) {
    for (unsigned t = 1; t < tenants; ++t) {
      uint64_t gp_value;
      __asm__ volatile("mv %0, gp" : "=r"(gp_value));
      seed_reg(t, 3, gp_value);
      seed_reg(t, 10, t);
      seed_reg(t, 12, tenants);
      seed_npc(t, (uint64_t)tenant_boot);
    }
    __asm__ volatile("fence rw, rw" ::: "memory");
  }
  current_tenant = 0;
  for (unsigned t = 0; t < tenants; ++t) saves[t].pc = (uint64_t)tenant_warm;
  __asm__ volatile("csrw mscratch, %0" : : "r"(&saves[0]) : "memory");
  __asm__ volatile("csrw satp, %0" : : "r"(tenant_satp[0]) : "memory");
  /* Enter tenant 0 in U mode through the common restore path. */
  uint64_t status;
  __asm__ volatile("csrr %0, mstatus" : "=r"(status));
  __asm__ volatile("csrw mstatus, %0" : : "r"(status & ~(UINT64_C(3) << 11)) : "memory");
  __asm__ volatile("csrw mepc, %0" : : "r"((uint64_t)tenant_warm) : "memory");
  register uint64_t a0 __asm__("a0") = 0;
  register uint64_t a1 __asm__("a1") = mode;
  register uint64_t a2 __asm__("a2") = tenants;
  __asm__ volatile("li sp, 0xc0000ff0\nmret" : : "r"(a0), "r"(a1), "r"(a2) : "memory");
  __builtin_unreachable();
}
