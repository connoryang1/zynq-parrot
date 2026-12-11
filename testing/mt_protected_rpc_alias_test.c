/*
 * Translation-tag isolation across the flush-free protected switch.
 *
 * Caller and server run in distinct Sv39 address spaces (hardware ASID tags
 * differ) whose code occupies the SAME virtual pages, 0x10000-0x19fff, backed
 * by different physical pages. Every protected round trip walks all ten code
 * pages on both sides, so 20 code pages thrash the ITLB and instruction-side
 * page walks run right across each pcall/preturn. No sfence.vma is executed
 * after setup. If any instruction (or data) translation of one domain is ever
 * used by the other, the foreign code shows up in that domain's counters:
 *   caller pages increment s2, server pages increment s3;
 *   the caller's s3 must stay 0, and the server's s2 must not change.
 * Both domains also read a private page at the same VA (0x40000) on every
 * call and must see their own value (data-side tag check).
 */

#include <stdint.h>

#include "bp_utils.h"
#include "../sel4/internal/blackparrot_rpc_abi.h"

#if BP_NUM_THREADS != 2 || (BP_NUM_CONTEXTS != 4 && BP_NUM_CONTEXTS != 10)
#error "The protected RPC test requires two resident slots and four or ten logical contexts"
#endif

#ifndef ALIAS_CALLS
#define ALIAS_CALLS 256
#endif
#define ALIAS_PAGES 10

#define MSTATUS_MPP_MASK (UINT64_C(3) << 11)
#define SV39_MODE        (UINT64_C(8) << 60)
#define SATP_ASID_SHIFT  44
#define CALLER_ASID      UINT64_C(2)
#define SERVER_ASID      UINT64_C(3)

#define CODE_VA      UINT64_C(0x10000)
#define PRIVATE_VA   UINT64_C(0x40000)
#define SHARED_VA    UINT64_C(0x50000)
#define STACK_VA     UINT64_C(0x60000)
#define STACK_TOP_VA (STACK_VA + UINT64_C(0xff0))

#define CALLER_PRIVATE_VALUE UINT64_C(0x1111222233334444)
#define SERVER_PRIVATE_VALUE UINT64_C(0x5555666677778888)

/* Shared-page result slots (64-bit words). */
#define SLOT_DONE           3
#define SLOT_CALLER_S2      8
#define SLOT_CALLER_S3      9
#define SLOT_CALLER_BAD     10
#define SLOT_SERVER_S2_BAD  11
#define SLOT_SERVER_PRIV    12
#define SLOT_SERVER_CALLS   13

static uint64_t caller_root[512] __attribute__((aligned(4096)));
static uint64_t caller_middle[512] __attribute__((aligned(4096)));
static uint64_t caller_leaf[512] __attribute__((aligned(4096)));
static uint64_t server_root[512] __attribute__((aligned(4096)));
static uint64_t server_middle[512] __attribute__((aligned(4096)));
static uint64_t server_leaf[512] __attribute__((aligned(4096)));
static uint64_t caller_private[512] __attribute__((aligned(4096)));
static uint64_t server_private[512] __attribute__((aligned(4096)));
static uint64_t shared_page[512] __attribute__((aligned(4096)));
static uint64_t caller_stack[512] __attribute__((aligned(4096)));
static uint64_t server_stack[512] __attribute__((aligned(4096)));

static uint64_t monitor_sp __attribute__((used));
static volatile uint64_t unexpected_mcause;
static volatile uint64_t unexpected_mepc;
static volatile uint64_t unexpected_mtval;
extern char alias_caller_pages[];
extern char alias_server_pages[];

#define STR2(x) #x
#define STR(x) STR2(x)

/* Ten caller pages then ten server pages, each page starting on a 4 KiB
 * boundary. Relative jumps between consecutive pages stay valid because the
 * virtual layout mirrors the physical layout page for page. */
__asm__(
  ".section .text.alias_pages,\"ax\",@progbits\n"
  ".option push\n.option norvc\n"
  ".balign 4096\n"
  ".global alias_caller_pages\nalias_caller_pages:\n"
  "c_entry:\n"
  "li s2, 0\nli s3, 0\nli s5, 0\nli s4, " STR(ALIAS_CALLS) "\n"
  "c_loop:\n"
  "addi s2, s2, 1\n"
  "li t0, 0x40000\nld t1, 0(t0)\nli t2, 0x1111222233334444\n"
  "beq t1, t2, 1f\naddi s5, s5, 1\n1: j c_p1\n"
  ".balign 4096\nc_p1: addi s2, s2, 1\nj c_p2\n"
  ".balign 4096\nc_p2: addi s2, s2, 1\nj c_p3\n"
  ".balign 4096\nc_p3: addi s2, s2, 1\nj c_p4\n"
  ".balign 4096\nc_p4: addi s2, s2, 1\nj c_p5\n"
  ".balign 4096\nc_p5: addi s2, s2, 1\nj c_p6\n"
  ".balign 4096\nc_p6: addi s2, s2, 1\nj c_p7\n"
  ".balign 4096\nc_p7: addi s2, s2, 1\nj c_p8\n"
  ".balign 4096\nc_p8: addi s2, s2, 1\nj c_p9\n"
  ".balign 4096\nc_p9:\n"
  "addi s2, s2, 1\n"
  "mv a0, s4\nli a1, 0\nli a2, 0\nli a3, 0\n"
  "li a4, 1\nli a5, 4\ncsrrw a4, 0x808, a4\n"
  "beqz a4, 2f\naddi s5, s5, 1\nj 3f\n"
  "2: addi t1, s4, 1\nbeq a0, t1, 3f\naddi s5, s5, 1\n"
  "3: addi s4, s4, -1\nbnez s4, c_loop\n"
  "li t0, 0x50000\n"
  "sd s2, " STR(SLOT_CALLER_S2) "*8(t0)\n"
  "sd s3, " STR(SLOT_CALLER_S3) "*8(t0)\n"
  "sd s5, " STR(SLOT_CALLER_BAD) "*8(t0)\n"
  "li t1, 1\nsd t1, " STR(SLOT_DONE) "*8(t0)\n"
  "ecall\n4: j 4b\n"
  ".balign 4096\n"
  ".global alias_server_pages\nalias_server_pages:\n"
  "s_p0:\n"
  "mv t5, s2\nli s3, 1\n"
  "li t0, 0x40000\nld t1, 0(t0)\nli t2, 0x5555666677778888\n"
  "beq t1, t2, 1f\nli t3, 1\nli t4, 0x50000\nsd t3, " STR(SLOT_SERVER_PRIV) "*8(t4)\n"
  "1: j s_p1\n"
  ".balign 4096\ns_p1: addi s3, s3, 1\nj s_p2\n"
  ".balign 4096\ns_p2: addi s3, s3, 1\nj s_p3\n"
  ".balign 4096\ns_p3: addi s3, s3, 1\nj s_p4\n"
  ".balign 4096\ns_p4: addi s3, s3, 1\nj s_p5\n"
  ".balign 4096\ns_p5: addi s3, s3, 1\nj s_p6\n"
  ".balign 4096\ns_p6: addi s3, s3, 1\nj s_p7\n"
  ".balign 4096\ns_p7: addi s3, s3, 1\nj s_p8\n"
  ".balign 4096\ns_p8: addi s3, s3, 1\nj s_p9\n"
  ".balign 4096\ns_p9:\n"
  "addi s3, s3, 1\n"
  "li t0, 0x50000\n"
  "beq s2, t5, 1f\nli t1, 1\nsd t1, " STR(SLOT_SERVER_S2_BAD) "*8(t0)\n"
  "1: li t1, 10\nbeq s3, t1, 2f\nli t1, 1\nsd t1, " STR(SLOT_SERVER_S2_BAD) "*8(t0)\n"
  "2: ld t1, " STR(SLOT_SERVER_CALLS) "*8(t0)\naddi t1, t1, 1\n"
  "sd t1, " STR(SLOT_SERVER_CALLS) "*8(t0)\n"
  "addi a0, a0, 1\nli a1, 0\nli a2, 0\nli a3, 0\nli a5, 4\n"
  "csrw 0x809, a0\n"
  ".rept 8\nnop\n.endr\n5: j 5b\n"
  ".balign 4096\n"
  ".option pop\n"
  ".text\n");

static inline void rpc_data_write(uint64_t value)
{
  __asm__ volatile("csrw 0x7c3, %0" : : "r"(value) : "memory");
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
  status |= rpc_stage(BP_RPC_FIELD_TOKEN, 1);
  status |= rpc_stage(BP_RPC_FIELD_CALLER_SATP, caller_satp);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_SATP, server_satp);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_ENTRY, server_entry);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_SP, STACK_TOP_VA);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_GP, 0);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_TP, 0);
  status |= rpc_stage(BP_RPC_FIELD_CALLER_BADGE, UINT64_C(0x99));
  status |= rpc_stage(BP_RPC_FIELD_CONFIG, bp_rpc_config_word_v2(4, 4, 0, 1));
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

static void map_low_page(uint64_t *leaf, uint64_t va, const void *pa,
                         uint64_t flags)
{
  leaf[(va >> 12) & UINT64_C(0x1ff)] =
    ((physical_address(pa) >> 12) << 10) | flags;
}

static void __attribute__((used, noinline, noreturn)) machine_finish(void)
{
  const uint64_t expected_s2 = (uint64_t)ALIAS_PAGES * ALIAS_CALLS;
  const int pass = shared_page[SLOT_DONE] == 1
                   && shared_page[SLOT_CALLER_S2] == expected_s2
                   && shared_page[SLOT_CALLER_S3] == 0
                   && shared_page[SLOT_CALLER_BAD] == 0
                   && shared_page[SLOT_SERVER_S2_BAD] == 0
                   && shared_page[SLOT_SERVER_PRIV] == 0
                   && shared_page[SLOT_SERVER_CALLS] == ALIAS_CALLS
                   && unexpected_mcause == 0;
  bp_print_string("alias done/caller_s2/caller_s3/caller_bad/server_bad/server_priv/server_calls: ");
  bp_hprint_uint64(shared_page[SLOT_DONE]);
  bp_hprint_uint64(shared_page[SLOT_CALLER_S2]);
  bp_hprint_uint64(shared_page[SLOT_CALLER_S3]);
  bp_hprint_uint64(shared_page[SLOT_CALLER_BAD]);
  bp_hprint_uint64(shared_page[SLOT_SERVER_S2_BAD]);
  bp_hprint_uint64(shared_page[SLOT_SERVER_PRIV]);
  bp_hprint_uint64(shared_page[SLOT_SERVER_CALLS]);
  bp_print_string("\nunexpected mcause/mepc/mtval: ");
  bp_hprint_uint64(unexpected_mcause);
  bp_hprint_uint64(unexpected_mepc);
  bp_hprint_uint64(unexpected_mtval);
  bp_print_string("\n");
  if (pass) {
    bp_print_string("[BSG-PASS] protected RPC translation tags isolate same-VA code\n");
    bp_finish(0);
  }
  bp_print_string("[BSG-FAIL] protected RPC translation tag alias\n");
  bp_finish(1);
  for (;;)
    ;
}

static void __attribute__((naked, aligned(4))) machine_trap_entry(void)
{
  __asm__ volatile(
    ".option push\n.option norvc\n"
    "csrr t0, mcause\nli t1, 8\nbne t0, t1, 1f\n"
    "csrr t0, mstatus\nli t1, 0x1800\nor t0, t0, t1\ncsrw mstatus, t0\n"
    "la t0, monitor_sp\nld sp, 0(t0)\n"
    "la t0, machine_finish\ncsrw mepc, t0\nmret\n"
    "1: la t1, unexpected_mcause\nsd t0, 0(t1)\n"
    "csrr t0, mepc\nla t1, unexpected_mepc\nsd t0, 0(t1)\n"
    "csrr t0, mtval\nla t1, unexpected_mtval\nsd t0, 0(t1)\n"
    "csrr t0, mstatus\nli t1, 0x1800\nor t0, t0, t1\ncsrw mstatus, t0\n"
    "la t0, monitor_sp\nld sp, 0(t0)\n"
    "la t0, machine_finish\ncsrw mepc, t0\nmret\n"
    ".option pop\n"
  );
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
    : : : "t0", "memory"
  );
#endif

  caller_root[0] = pointer_pte(caller_middle);
  caller_middle[0] = pointer_pte(caller_leaf);
  server_root[0] = pointer_pte(server_middle);
  server_middle[0] = pointer_pte(server_leaf);
  for (unsigned page = 0; page < ALIAS_PAGES; page++) {
    map_low_page(caller_leaf, CODE_VA + page * UINT64_C(0x1000),
                 alias_caller_pages + page * 0x1000, rx);
    map_low_page(server_leaf, CODE_VA + page * UINT64_C(0x1000),
                 alias_server_pages + page * 0x1000, rx);
  }
  map_low_page(caller_leaf, PRIVATE_VA, caller_private, rw);
  map_low_page(caller_leaf, SHARED_VA, shared_page, rw);
  map_low_page(caller_leaf, STACK_VA, caller_stack, rw);
  map_low_page(server_leaf, PRIVATE_VA, server_private, rw);
  map_low_page(server_leaf, SHARED_VA, shared_page, rw);
  map_low_page(server_leaf, STACK_VA, server_stack, rw);
  caller_private[0] = CALLER_PRIVATE_VALUE;
  server_private[0] = SERVER_PRIVATE_VALUE;

  const uint64_t caller_satp = SV39_MODE | (CALLER_ASID << SATP_ASID_SHIFT)
                               | (physical_address(caller_root) >> 12);
  const uint64_t server_satp = SV39_MODE | (SERVER_ASID << SATP_ASID_SHIFT)
                               | (physical_address(server_root) >> 12);
  for (int i = 0; i < 16; ++i)
    shared_page[i] = 0;
  unexpected_mcause = 0;
  unexpected_mepc = 0;
  unexpected_mtval = 0;
  __asm__ volatile("mv %0, sp" : "=r"(monitor_sp));
  __asm__ volatile("csrw medeleg, zero\ncsrw mideleg, zero" ::: "memory");
  __asm__ volatile("csrw mtvec, %0" : : "r"((uint64_t)machine_trap_entry) : "memory");

  const uint64_t install = rpc_install_descriptor(caller_satp, server_satp, CODE_VA);
  if (install != BP_RPC_CONTROL_OK) {
    bp_print_string("[BSG-FAIL] protected RPC descriptor installation\n");
    bp_hprint_uint64(install);
    bp_finish(1);
  }
  __asm__ volatile("csrw satp, %0\nsfence.vma" : : "r"(caller_satp) : "memory");
  __asm__ volatile("csrw mepc, %0" : : "r"(CODE_VA) : "memory");
  __asm__ volatile("csrr %0, mstatus" : "=r"(status));
  status &= ~MSTATUS_MPP_MASK;
  __asm__ volatile("csrw mstatus, %0" : : "r"(status) : "memory");
  __asm__ volatile("li sp, 0x60ff0\nmret" : : : "memory");
  __builtin_unreachable();
}
