/* Execute the common C runtime and ordinary libc plugin in two separately
 * linked Sv39 images. Measure full marshalling/dispatch/copy-out operations
 * with the physical cycle counter, then exercise existing v2 fault recovery. */

#include <stdint.h>

#include "prpc_target_metadata.h"
#include "prpc_layout.h"
#ifdef PRPC_WORKLOAD_TEST
#include "prpc_benchmark_report.h"
#include "../software/tests/library_fixture_names.h"
static volatile uint64_t prpc_benchmark_config __attribute__((used)) = (UINT64_C(15) << 16) | 2;
#endif
#include "bp_utils.h"
#include "../sel4/internal/blackparrot_rpc_abi.h"

#if BP_NUM_THREADS != 2 || (BP_NUM_CONTEXTS != 4 && BP_NUM_CONTEXTS != 10)
#error "The protected RPC library test requires two resident hardware slots"
#endif

#define MSTATUS_MPP_MASK (UINT64_C(3) << 11)
#define SV39_MODE        (UINT64_C(8) << 60)
#define SATP_ASID_SHIFT  44

#define CALLER_ENTRY_VA  PRPC_CALLER_BASE
#define SERVER_ENTRY_VA  PRPC_SERVER_BASE
#define PRIVATE_VA       PRPC_PRIVATE_PAGE
#define CALLER_SHARED_VA PRPC_CALLER_SHARED
#define STACK_VA         PRPC_CALLER_STACK
#define SERVER_STACK_VA  PRPC_SERVER_STACK
#define SERVER_SHARED_VA PRPC_SERVER_SHARED
#define STACK_TOP_VA     (SERVER_STACK_VA + PRPC_STACK_SIZE - 16)

#define RPC_CAPABILITY          UINT64_C(1)
static uint64_t caller_root[512] __attribute__((aligned(4096)));
static uint64_t caller_middle[512] __attribute__((aligned(4096)));
static uint64_t caller_leaf[512] __attribute__((aligned(4096)));
static uint64_t server_root[512] __attribute__((aligned(4096)));
static uint64_t server_middle[512] __attribute__((aligned(4096)));
static uint64_t server_leaf[512] __attribute__((aligned(4096)));

static uint64_t shared_page[PRPC_SHARED_SIZE/8] __attribute__((aligned(4096)));
static uint64_t caller_stack[PRPC_STACK_SIZE/8] __attribute__((aligned(4096)));
static uint64_t server_stack[PRPC_STACK_SIZE/8] __attribute__((aligned(4096)));

#ifdef PRPC_GRAPHITE_TEST
/* The shaper uses a normal private heap. Its program and the caller's font
 * stay in their original disjoint image mappings. */
static uint64_t graphite_heap_leaf[512] __attribute__((aligned(4096)));
static unsigned char graphite_heap[0x100000] __attribute__((aligned(4096)));
#endif

static uint64_t server_satp_value __attribute__((used));
static uint64_t monitor_sp __attribute__((used));
static volatile uint64_t unexpected_mcause;
static volatile uint64_t unexpected_mepc;
static volatile uint64_t unexpected_mtval;

extern const unsigned char prpc_client_image[], prpc_server_image[];

static inline void rpc_data_write(uint64_t value)
{
  __asm__ volatile("csrw 0x7c3, %0" : : "r"(value) : "memory");
}

static void seed_server_register(unsigned reg, uint64_t value)
{
  const unsigned context_width = BP_NUM_CONTEXTS <= 4 ? 2 : 4;
  const uint64_t encoded = (value & ((UINT64_C(1) << 39) - 1))
                           | (UINT64_C(1) << 39)
                           | ((uint64_t)reg << (39 + context_width));
  __asm__ volatile("csrw 0x802, %0" : : "r"(encoded) : "memory");
}

static uint64_t rpc_stage(bp_rpc_descriptor_field_t field, uint64_t value)
{
  uint64_t status;
  rpc_data_write(value);
  const uint64_t control =
    bp_rpc_control_word(BP_RPC_CONTROL_STAGE, field, 0);
  __asm__ volatile("csrw 0x7c4, %1\ncsrr %0, 0x7c4"
                   : "=r"(status) : "r"(control) : "memory");
  return status;
}

static uint64_t rpc_control(uint64_t control)
{
  uint64_t status;
  __asm__ volatile("csrw 0x7c4, %1\ncsrr %0, 0x7c4"
                   : "=r"(status) : "r"(control) : "memory");
  return status;
}

static uint64_t rpc_install_descriptor(uint64_t caller_satp,
                                       uint64_t server_satp,
                                       uint64_t server_entry)
{
  uint64_t status = 0;
  status |= rpc_stage(BP_RPC_FIELD_TOKEN, RPC_CAPABILITY);
  status |= rpc_stage(BP_RPC_FIELD_CALLER_SATP, caller_satp);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_SATP, server_satp);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_ENTRY, server_entry);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_SP, STACK_TOP_VA);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_GP, 0);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_TP, 0);
  status |= rpc_stage(BP_RPC_FIELD_CALLER_BADGE, UINT64_C(0x42));
  status |= rpc_stage(BP_RPC_FIELD_CONFIG,
#ifdef PRPC_WORKLOAD_TEST
    bp_rpc_config_word(4, 1, 0, 1)
#else
    bp_rpc_config_word_v2(4, 1, 0, 1)
#endif
    );
  if (status != BP_RPC_CONTROL_OK)
    return status;
  for (unsigned component = 0; component < BP_RPC_PREPARE_COMPONENTS;
       component++) {
    status = rpc_control(bp_rpc_prepare_word(
      (bp_rpc_prepare_component_t)component, 0));
    if (status != BP_RPC_CONTROL_OK)
      return status;
  }
  return rpc_control(bp_rpc_control_word(BP_RPC_CONTROL_COMMIT,
                                          BP_RPC_FIELD_TOKEN, 0));
}

static inline uint64_t physical_address(const void *ptr)
{
  return (uint64_t)ptr & UINT64_C(0xffffffff);
}

static inline uint64_t pointer_pte(const void *ptr)
{
  return ((physical_address(ptr) >> 12) << 10) | PTE_V;
}

static inline uint64_t leaf_pte(const void *ptr, uint64_t flags)
{
  return ((physical_address(ptr) >> 12) << 10) | flags;
}

static void map_low_page(uint64_t *leaf, uint64_t va, const void *pa,
                         uint64_t flags)
{
  leaf[(va >> 12) & UINT64_C(0x1ff)] = leaf_pte(pa, flags);
}

static void __attribute__((used, noinline, noreturn)) machine_finish(void)
{
  volatile uint64_t *report = shared_page + 1536;
  int separated = 1;
  for (uint64_t offset = 0; offset < PRPC_SERVER_IMAGE_SIZE; offset += 4096)
    separated &= caller_leaf[(SERVER_ENTRY_VA + offset) >> 12] == 0;
  for (uint64_t offset = 0; offset < PRPC_CLIENT_IMAGE_SIZE; offset += 4096)
    separated &= server_leaf[(CALLER_ENTRY_VA + offset) >> 12] == 0;
  for (unsigned i = 0; i < PRPC_SHARED_PAGES; i++) {
    separated &= caller_leaf[(SERVER_SHARED_VA >> 12) + i] == 0;
    separated &= server_leaf[(CALLER_SHARED_VA >> 12) + i] == 0;
    separated &= caller_leaf[(CALLER_SHARED_VA >> 12) + i]
                 == server_leaf[(SERVER_SHARED_VA >> 12) + i];
  }
#if defined(PRPC_GRAPHITE_TEST)
  rpc_data_write(RPC_CAPABILITY);
  const uint64_t revoke = rpc_control(bp_rpc_control_word(
      BP_RPC_CONTROL_REVOKE, BP_RPC_FIELD_TOKEN, 0));
  int pass = report[0] == UINT64_C(0x4752415048495445) && separated &&
             !unexpected_mcause && revoke == BP_RPC_CONTROL_OK;
  bp_print_string("GRAPHITE report ");
  for (unsigned i = 0; i < 32; ++i) { bp_hprint_uint64(report[i]); bp_print_string(" "); }
  bp_print_string(" separated/revoke "); bp_hprint_uint64(separated); bp_hprint_uint64(revoke);
  bp_print_string(" trap "); bp_hprint_uint64(unexpected_mcause);
  bp_hprint_uint64(unexpected_mepc); bp_hprint_uint64(unexpected_mtval);
  bp_print_string("\n");
  if (pass) bp_print_string("[BSG-PASS] Graphite glyphs and positions\n");
  else bp_print_string("[BSG-FAIL] Graphite shaping\n");
#elif defined(PRPC_WORKLOAD_TEST)
  const prpc_benchmark_report *bench = (const void *)(shared_page + PRPC_REPORT_OFFSET/8);
  rpc_data_write(RPC_CAPABILITY);
  const uint64_t query = rpc_control(bp_rpc_control_word(
      BP_RPC_CONTROL_READ_STATUS, BP_RPC_FIELD_TOKEN, 0));
  rpc_data_write(RPC_CAPABILITY);
  const uint64_t revoke = rpc_control(bp_rpc_control_word(
      BP_RPC_CONTROL_REVOKE, BP_RPC_FIELD_TOKEN, 0));
  int pass = bench->verdict == PRPC_BENCH_PASS && separated && unexpected_mcause == 0
             && query == BP_RPC_CONTROL_OK && revoke == BP_RPC_CONTROL_OK
             && bench->count > 0 && bench->count <= PRPC_BENCH_ROWS;
  bp_print_string("PRPC_LIBRARY_TARGET config="); bp_hprint_uint64(bench->config);
  bp_print_string(" rows="); bp_hprint_uint64(bench->count); bp_print_string("\n");
  if (pass) for (unsigned row = 0; row < bench->count; row++) {
    const prpc_benchmark_row *r = &bench->rows[row];
    if (r->fixture >= PRPC_FIXTURE_NAME_COUNT || !r->samples || r->samples > PRPC_BENCH_SAMPLES) {
      pass = 0; break;
    }
    bp_print_string("PRPC_LIBRARY_CYCLES name="); bp_print_string((char *)prpc_fixture_names[r->fixture]);
    bp_print_string(" fields=");
    const uint64_t *fields = (const uint64_t *)r;
    for (unsigned field = 0; field < 13; field++) { bp_hprint_uint64(fields[field]); bp_print_string(" "); }
    bp_print_string(" raw=");
    for (unsigned sample = 0; sample < r->samples; sample++) { bp_hprint_uint64(r->raw[sample]); bp_print_string(" "); }
    bp_print_string("\n");
  }
  if (pass) bp_print_string("[BSG-PASS] protected real library operations\n");
  else {
    bp_print_string("[BSG-FAIL] protected real library operations verdict/trap: ");
    bp_hprint_uint64(bench->verdict); bp_hprint_uint64(unexpected_mcause);
    bp_hprint_uint64(unexpected_mepc); bp_hprint_uint64(unexpected_mtval); bp_print_string("\n");
  }
#else
  rpc_data_write(RPC_CAPABILITY);
  const uint64_t query = rpc_control(bp_rpc_control_word(
      BP_RPC_CONTROL_READ_STATUS, BP_RPC_FIELD_TOKEN, 0));
  rpc_data_write(RPC_CAPABILITY);
  const uint64_t fault_status = rpc_control(bp_rpc_fault_read_word(BP_RPC_FAULT_CAUSE, 0));
  uint64_t cause;
  __asm__ volatile("csrr %0, 0x7c3" : "=r"(cause));
  rpc_data_write(RPC_CAPABILITY);
  const uint64_t pc_status = rpc_control(bp_rpc_fault_read_word(BP_RPC_FAULT_PC, 0));
  uint64_t fault_pc;
  __asm__ volatile("csrr %0, 0x7c3" : "=r"(fault_pc));
  rpc_data_write(RPC_CAPABILITY);
  const uint64_t revoke = rpc_control(bp_rpc_control_word(
      BP_RPC_CONTROL_REVOKE, BP_RPC_FIELD_TOKEN, 0));
  const int pass = report[0] == UINT64_C(0x5052504350415353) && separated
                   && query == BP_RPC_CONTROL_FAULTED && fault_status == BP_RPC_CONTROL_OK
                   && cause == 2 && pc_status == BP_RPC_CONTROL_OK
                   && fault_pc == PRPC_SERVER_FAULT_PC && revoke == BP_RPC_CONTROL_OK
                   && unexpected_mcause == 0;
  bp_print_string("PRPC target verdict/init/first/median/p95/direct-median/direct-p95 cycles: ");
  for (unsigned i = 0; i < 7; i++) { bp_hprint_uint64(report[i]); bp_print_string(" "); }
  bp_print_string("\nPRPC target isolation/query/cause/pc/revoke/trap: ");
  bp_hprint_uint64(separated); bp_hprint_uint64(query); bp_hprint_uint64(cause);
  bp_hprint_uint64(fault_pc); bp_hprint_uint64(revoke); bp_hprint_uint64(unexpected_mcause);
  bp_hprint_uint64(unexpected_mepc); bp_hprint_uint64(unexpected_mtval);
  bp_print_string("\n");
  if (pass) bp_print_string("[BSG-PASS] generic protected library runtime and complete operation\n");
  else bp_print_string("[BSG-FAIL] generic protected library runtime\n");
#endif
  bp_finish(!pass);
  for (;;) ;
}

static void __attribute__((naked, aligned(4))) machine_trap_entry(void)
{
  __asm__ volatile(
    ".option push\n.option norvc\n"
    "csrr t0, mcause\nli t1, 8\nbne t0, t1, 1f\n"
    "csrr t0, mstatus\nli t1, 0x1800\nor t0, t0, t1\n"
    "csrw mstatus, t0\n"
    "la t0, monitor_sp\nld sp, 0(t0)\n"
    "la t0, machine_finish\ncsrw mepc, t0\nmret\n"
    "1: la t1, unexpected_mcause\nsd t0, 0(t1)\n"
    "csrr t0, mepc\nla t1, unexpected_mepc\nsd t0, 0(t1)\n"
    "csrr t0, mtval\nla t1, unexpected_mtval\nsd t0, 0(t1)\n"
    "csrr t0, mstatus\nli t1, 0x1800\nor t0, t0, t1\n"
    "csrw mstatus, t0\n"
    "la t0, monitor_sp\nld sp, 0(t0)\n"
    "la t0, machine_finish\ncsrw mepc, t0\nmret\n"
    ".option pop\n");
}

int main(void)
{
  const uint64_t rx = PTE_V | PTE_R | PTE_X | PTE_U | PTE_A;
  const uint64_t rw = PTE_V | PTE_R | PTE_W | PTE_U | PTE_A | PTE_D;
  uint64_t status;

#ifndef BP_FPGA_PROGRAM
  __asm__ volatile(
    "csrr t0, dcsr\nori t0, t0, 3\ncsrw dcsr, t0\n"
    "la t0, 1f\ncsrw dpc, t0\ndret\n1:"
    : : : "t0", "memory");
#endif

  caller_root[0] = pointer_pte(caller_middle);
  caller_middle[0] = pointer_pte(caller_leaf);
  server_root[0] = pointer_pte(server_middle);
  server_middle[0] = pointer_pte(server_leaf);
  for (uint64_t offset = 0; offset < PRPC_CLIENT_IMAGE_SIZE; offset += 4096)
    map_low_page(caller_leaf, CALLER_ENTRY_VA + offset, prpc_client_image + offset,
        offset < PRPC_CLIENT_RW_OFFSET ? rx : rw);
  for (uint64_t offset = 0; offset < PRPC_SERVER_IMAGE_SIZE; offset += 4096)
    map_low_page(server_leaf, SERVER_ENTRY_VA + offset, prpc_server_image + offset,
        offset < PRPC_SERVER_RW_OFFSET ? rx : rw);
  for (unsigned i = 0; i < PRPC_SHARED_PAGES; i++) {
    map_low_page(caller_leaf, CALLER_SHARED_VA + i * 4096, shared_page + i * 512, rw);
    map_low_page(server_leaf, SERVER_SHARED_VA + i * 4096, shared_page + i * 512, rw);
  }
  for (unsigned i = 0; i < PRPC_STACK_PAGES; i++) {
    map_low_page(caller_leaf, STACK_VA + i * 4096, caller_stack + i * 512, rw);
    map_low_page(server_leaf, SERVER_STACK_VA + i * 4096, server_stack + i * 512, rw);
  }

#ifdef PRPC_GRAPHITE_TEST
  server_middle[1] = pointer_pte(graphite_heap_leaf);
  for (unsigned i = 0; i < sizeof(graphite_heap)/4096; ++i)
    graphite_heap_leaf[i] = leaf_pte(graphite_heap + 4096*i, rw);
#endif
  const uint64_t caller_satp = SV39_MODE
                               | (physical_address(caller_root) >> 12);
  server_satp_value = SV39_MODE | (UINT64_C(1) << SATP_ASID_SHIFT)
                      | (physical_address(server_root) >> 12);
  for (int i = 0; i < PRPC_SHARED_SIZE/8; ++i)
    shared_page[i] = 0;
#ifdef PRPC_WORKLOAD_TEST
  shared_page[PRPC_REPORT_OFFSET/8 + 2] = prpc_benchmark_config;
#endif
  unexpected_mcause = 0;
  unexpected_mepc = 0;
  unexpected_mtval = 0;
  __asm__ volatile("mv %0, sp" : "=r"(monitor_sp));

  __asm__ volatile("csrw medeleg, zero\ncsrw mideleg, zero" ::: "memory");
  __asm__ volatile("csrw mtvec, %0" : : "r"((uint64_t)machine_trap_entry)
                   : "memory");
  seed_server_register(8, UINT64_C(0x11111));
  seed_server_register(18, UINT64_C(0x22222));

  const uint64_t service_va = SERVER_ENTRY_VA;
  if (rpc_install_descriptor(caller_satp, server_satp_value, service_va)
      != BP_RPC_CONTROL_OK)
    machine_finish();

  __asm__ volatile("csrw satp, %0\nsfence.vma"
                   : : "r"(caller_satp) : "memory");
  __asm__ volatile("csrw mepc, %0" : : "r"(CALLER_ENTRY_VA) : "memory");
  __asm__ volatile("csrr %0, mstatus" : "=r"(status));
  status &= ~MSTATUS_MPP_MASK;
  __asm__ volatile("csrw mstatus, %0" : : "r"(status) : "memory");
  __asm__ volatile("mv sp, %0\nmret" : : "r"((uint64_t)(PRPC_CALLER_STACK + PRPC_STACK_SIZE - 16)) : "memory");
  __builtin_unreachable();
}
