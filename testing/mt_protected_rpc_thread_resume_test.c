/*
 * Exercise a passive resident hardware thread across protected replies.
 * Two normal generations retain live register/stack state; a later resumed
 * fault is terminal, and a fresh generation starts at the fixed entry again.
 * This is a functional test and makes no performance claim.
 */

#include <stdint.h>

#include "bp_utils.h"
#include "../sel4/internal/blackparrot_rpc_abi.h"

#if BP_NUM_THREADS != 2 || (BP_NUM_CONTEXTS != 4 && BP_NUM_CONTEXTS != 10)
#error "The thread-resume test requires two resident slots and four or ten contexts"
#endif

#define MSTATUS_MPP_MASK (UINT64_C(3) << 11)
#define SV39_MODE (UINT64_C(8) << 60)
#define SATP_ASID_SHIFT 44
#define CALLER_ENTRY_VA UINT64_C(0x10000)
#define SERVER_ENTRY_VA UINT64_C(0x20000)
#define PRIVATE_VA UINT64_C(0x40000)
#define SHARED_VA UINT64_C(0x50000)
#define STACK_VA UINT64_C(0x60000)
#define STACK_TOP_VA UINT64_C(0x60ff0)
#define CALLER_PRIVATE_VALUE UINT64_C(0x1111222233334444)
#define SERVER_PRIVATE_VALUE UINT64_C(0x5555666677778888)

#ifdef RPC_THREAD_RESUME_PAGEFAULT_TEST
#define EXPECTED_EFFECTS 1u
#define EXPECTED_RETAINED_STATE 0u
#else
#define EXPECTED_EFFECTS 2u
#define EXPECTED_RETAINED_STATE 1u
#endif

enum {
  shared_token,
  shared_old_token,
  shared_fault_mode,
  shared_bootstraps,
  shared_effects,
  shared_verdict,
  shared_server_failure,
  shared_retry_outcome,
  shared_retained_state,
};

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

static uint64_t caller_satp_value;
static uint64_t server_satp_value;
static uint64_t monitor_sp __attribute__((used));
static volatile uint64_t unexpected_mcause;
static volatile uint64_t unexpected_mepc;
static volatile uint64_t unexpected_mtval;
static unsigned scenario;
static unsigned verified_generations;
static uint64_t observed_fault_pc;

extern void caller_code_end(void);
extern void server_service(void);
extern void server_fault_instruction(void);
extern void server_code_end(void);
#ifdef RPC_THREAD_RESUME_PAGEFAULT_TEST
extern void server_first_reply_instruction(void);
#endif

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

static void rpc_data_write(uint64_t value)
{
  __asm__ volatile("csrw 0x7c3, %0" : : "r"(value) : "memory");
}

static uint64_t rpc_control(uint64_t control)
{
  uint64_t status;
  __asm__ volatile("csrw 0x7c4, %1\ncsrr %0, 0x7c4"
                   : "=r"(status) : "r"(control) : "memory");
  return status;
}

static uint64_t rpc_stage(bp_rpc_descriptor_field_t field, uint64_t value)
{
  rpc_data_write(value);
  return rpc_control(bp_rpc_control_word(BP_RPC_CONTROL_STAGE, field, 0));
}

static uint64_t rpc_query(uint64_t token)
{
  rpc_data_write(token);
  return rpc_control(bp_rpc_control_word(BP_RPC_CONTROL_READ_STATUS,
                                          BP_RPC_FIELD_TOKEN, 0));
}

static uint64_t rpc_revoke(uint64_t token)
{
  rpc_data_write(token);
  return rpc_control(bp_rpc_control_word(BP_RPC_CONTROL_REVOKE,
                                          BP_RPC_FIELD_TOKEN, 0));
}

static uint64_t rpc_fault_read(uint64_t token,
                               bp_rpc_fault_component_t component,
                               uint64_t *status)
{
  uint64_t value;
  rpc_data_write(token);
  *status = rpc_control(bp_rpc_fault_read_word(component, 0));
  __asm__ volatile("csrr %0, 0x7c3" : "=r"(value));
  return value;
}

static uint64_t rpc_install_descriptor(uint64_t token, uint64_t entry)
{
  uint64_t status = 0;
  status |= rpc_stage(BP_RPC_FIELD_TOKEN, token);
  status |= rpc_stage(BP_RPC_FIELD_CALLER_SATP, caller_satp_value);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_SATP, server_satp_value);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_ENTRY, entry);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_SP, STACK_TOP_VA);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_GP, 0);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_TP, 0);
  status |= rpc_stage(BP_RPC_FIELD_CALLER_BADGE, UINT64_C(0x99));
  status |= rpc_stage(BP_RPC_FIELD_CONFIG,
                       bp_rpc_config_word_v3(4, 4, 0, 1));
  if (status != BP_RPC_CONTROL_OK)
    return status;

  for (unsigned component = 0; component < BP_RPC_PREPARE_COMPONENTS;
       component++) {
    /* PREPARE and an older scalar writeback share a physical write port. */
    for (unsigned retry = 0; retry < 8; retry++) {
      status = rpc_control(bp_rpc_prepare_word(
        (bp_rpc_prepare_component_t)component, 0));
      if (status != BP_RPC_CONTROL_BUSY)
        break;
      __asm__ volatile("nop\nnop\nnop\nnop\nnop\nnop\nnop\nnop"
                         : : : "memory");
    }
    if (status != BP_RPC_CONTROL_OK)
      return status;
  }
  return rpc_control(bp_rpc_control_word(BP_RPC_CONTROL_COMMIT,
                                          BP_RPC_FIELD_TOKEN, 0));
}

static void __attribute__((naked, noinline, used, aligned(4096)))
caller_entry(void)
{
  __asm__ volatile(
    ".option push\n.option norvc\n"
    "li t6, 0x40000\nli t1, 0x1111222233334444\nsd t1, 0(t6)\n"
    /* First accepted call always enters this generation's fixed entry. */
    "li a0, 0x11\nli a1, 0x22\nli a2, 0x33\nli a3, 0x44\n"
    "li t6, 0x50000\nld a4, 0(t6)\nli a5, 4\n"
    "csrrw a4, 0x808, a4\n"
    "li t5, 0x101\nbnez a4, caller_fail\n"
    "li t1, 4\nbne a5, t1, caller_fail\n"
    "li t1, 0xa1\nbne a0, t1, caller_fail\n"
    "li t1, 0xb1\nbne a1, t1, caller_fail\n"
    "li t1, 0xc1\nbne a2, t1, caller_fail\n"
    "li t1, 0xd1\nbne a3, t1, caller_fail\n"
    /* A stale prior generation cannot consume the suspended continuation. */
    "li t6, 0x50000\nld a4, 8(t6)\nbeqz a4, caller_second\n"
    "li a0, 0xee\nli a1, 0\nli a2, 0\nli a3, 0\nli a5, 4\n"
    "csrrw a4, 0x808, a4\n"
    "li t5, 0x102\nli t1, 2\nbne a4, t1, caller_fail\n"
    "li t1, 0xee\nbne a0, t1, caller_fail\n"
    "li t6, 0x50000\nld t1, 24(t6)\nli t2, 1\n"
    "bne t1, t2, caller_fail\nld t1, 32(t6)\nbne t1, t2, caller_fail\n"
    "caller_second:\n"
    /* Only two words are transmitted; poisoned upper words must be zeroed. */
    "li a0, 0x55\nli a1, 0x66\nli a2, 0xdead\nli a3, 0xbeef\n"
    "li t6, 0x50000\nld a4, 0(t6)\nli a5, 2\n"
    "csrrw a4, 0x808, a4\n"
    "li t6, 0x50000\nld t1, 16(t6)\nbnez t1, caller_fault_reply\n"
    "li t5, 0x103\nbnez a4, caller_fail\n"
    "li t1, 4\nbne a5, t1, caller_fail\n"
    "li t1, 0xa2\nbne a0, t1, caller_fail\n"
    "li t1, 0xb2\nbne a1, t1, caller_fail\n"
    "li t1, 0xc2\nbne a2, t1, caller_fail\n"
    "li t1, 0xd2\nbne a3, t1, caller_fail\nj caller_success\n"
    "caller_fault_reply:\n"
    "li t5, 0x104\nli t1, 3\nbne a4, t1, caller_fail\n"
    "li t1, 1\nbne a5, t1, caller_fail\n"
    "or t1, a0, a1\nor t1, t1, a2\nor t1, t1, a3\nbnez t1, caller_fail\n"
    /* The faulting request is committed; retry cannot perform another effect. */
    "li a0, 0x77\nli a1, 0x88\nli a2, 0\nli a3, 0\n"
    "li t6, 0x50000\nld a4, 0(t6)\nli a5, 2\n"
    "csrrw a4, 0x808, a4\n"
    "li t6, 0x50000\nsd a4, 56(t6)\n"
    "li t5, 0x105\nli t1, 2\nbne a4, t1, caller_fail\n"
    "ld t1, 32(t6)\n"
#ifdef RPC_THREAD_RESUME_PAGEFAULT_TEST
    "li t2, 1\n"
#else
    "li t2, 2\n"
#endif
    "bne t1, t2, caller_fail\n"
    "caller_success:\nli t6, 0x50000\nli t1, 1\nsd t1, 40(t6)\n"
    "ecall\n1: j 1b\n"
    "caller_fail:\nli t6, 0x50000\nsd t5, 40(t6)\n"
    "sd a0, 72(t6)\nsd a1, 80(t6)\nsd a2, 88(t6)\n"
    "sd a3, 96(t6)\nsd a4, 104(t6)\nsd a5, 112(t6)\n"
    "ecall\n2: j 2b\n"
    ".global caller_code_end\ncaller_code_end:\n"
    ".option pop\n"
  );
}

static void __attribute__((naked, noinline, used, aligned(4096)))
server_entry(void)
{
  __asm__ volatile(
    ".option push\n.option norvc\n"
    ".global server_service\nserver_service:\n"
    "li t6, 0x50000\nld t1, 24(t6)\naddi t1, t1, 1\nsd t1, 24(t6)\n"
    /* Every fresh generation must have bootstrap SP, badge and clean GPRs. */
    "li t5, 0x201\nli t1, 0x60ff0\nbne sp, t1, server_fail\n"
    "li t5, 0x202\nli t1, 0x99\nbne s1, t1, server_fail\n"
    "li t5, 0x203\nbnez s2, server_fail\n"
    "li t5, 0x204\nbnez t0, server_fail\n"
    "li t5, 0x205\nbnez gp, server_fail\n"
    "li t5, 0x206\nbnez tp, server_fail\n"
    "li t5, 0x207\nli t1, 0x11\nbne a0, t1, server_fail\n"
    "li t5, 0x208\nli t1, 0x22\nbne a1, t1, server_fail\n"
    "li t5, 0x209\nli t1, 0x33\nbne a2, t1, server_fail\n"
    "li t5, 0x20a\nli t1, 0x44\nbne a3, t1, server_fail\n"
    "li t5, 0x20b\nli t1, 4\nbne a5, t1, server_fail\n"
    "li t6, 0x40000\nli t1, 0x5555666677778888\nsd t1, 0(t6)\n"
    /* This live frame and register state belong to the suspended thread. */
    "addi sp, sp, -32\nli s1, 0x111\nli s2, 0x222\nli t0, 0x333\n"
    "li gp, 0x555\nli tp, 0x666\nli t1, 0x444\nsd t1, 0(sp)\n"
    "li t6, 0x50000\nld t1, 32(t6)\naddi t1, t1, 1\nsd t1, 32(t6)\n"
    "li a0, 0xa1\nli a1, 0xb1\nli a2, 0xc1\nli a3, 0xd1\nli a5, 4\n"
#ifdef RPC_THREAD_RESUME_PAGEFAULT_TEST
    /* Jump over inert padding to the last instruction of the mapped page.
     * The first reply succeeds, then its saved continuation is unmapped. */
    "j server_first_reply_instruction\n"
    "server_fail:\nli t6, 0x50000\nsd t5, 48(t6)\n"
    "sd sp, 120(t6)\nsd s1, 128(t6)\nsd s2, 136(t6)\n"
    "sd t0, 144(t6)\nsd gp, 152(t6)\nsd tp, 160(t6)\n"
    "li a0, -2\nli a1, 0\nli a2, 0\nli a3, 0\nli a5, 4\n"
    "csrw 0x809, a0\n4: j 4b\n"
    ".org server_service + 4092\n"
    ".global server_first_reply_instruction\nserver_first_reply_instruction:\n"
    "csrw 0x809, a0\n"
    /* The physical bytes exist, but this second virtual page is not mapped. */
    ".global server_fault_instruction\nserver_fault_instruction:\n.word 0\n"
    "3: j 3b\n"
#else
    "csrw 0x809, a0\n"
    "server_resume:\n"
    /* Check SP before dereferencing it, retaining useful failure diagnostics. */
    "li t5, 0x221\nli t1, 0x60fd0\nbne sp, t1, server_fail\n"
    "li t5, 0x222\nli t1, 0x111\nbne s1, t1, server_fail\n"
    "li t5, 0x223\nli t1, 0x222\nbne s2, t1, server_fail\n"
    "li t5, 0x224\nli t1, 0x333\nbne t0, t1, server_fail\n"
    "li t5, 0x225\nli t1, 0x555\nbne gp, t1, server_fail\n"
    "li t5, 0x226\nli t1, 0x666\nbne tp, t1, server_fail\n"
    "li t5, 0x227\nld t1, 0(sp)\nli t2, 0x444\nbne t1, t2, server_fail\n"
    "li t5, 0x228\nli t1, 0x55\nbne a0, t1, server_fail\n"
    "li t5, 0x229\nli t1, 0x66\nbne a1, t1, server_fail\n"
    "li t5, 0x22a\nbnez a2, server_fail\n"
    "li t5, 0x22b\nbnez a3, server_fail\n"
    "li t5, 0x22c\nli t1, 2\nbne a5, t1, server_fail\n"
    "li t6, 0x50000\nli t1, 1\nsd t1, 64(t6)\n"
    "ld t1, 32(t6)\naddi t1, t1, 1\nsd t1, 32(t6)\n"
    "ld t1, 16(t6)\nbnez t1, server_fault_instruction\n"
    "li a0, 0xa2\nli a1, 0xb2\nli a2, 0xc2\nli a3, 0xd2\nli a5, 4\n"
    "csrw 0x809, a0\n"
    /* Fresh generation reuse must not resume this old continuation. */
    ".global server_fault_instruction\nserver_fault_instruction:\n.word 0\n"
    "3: j 3b\n"
    "server_fail:\nli t6, 0x50000\nsd t5, 48(t6)\n"
    "sd sp, 120(t6)\nsd s1, 128(t6)\nsd s2, 136(t6)\n"
    "sd t0, 144(t6)\nsd gp, 152(t6)\nsd tp, 160(t6)\n"
    "li a0, -2\nli a1, 0\nli a2, 0\nli a3, 0\nli a5, 4\n"
    "csrw 0x809, a0\n4: j 4b\n"
#endif
    ".global server_code_end\nserver_code_end:\n"
    ".option pop\n"
  );
}

static void __attribute__((noreturn)) fail(uint64_t reason)
{
#ifdef RPC_THREAD_RESUME_PAGEFAULT_TEST
  bp_print_string("[BSG-FAIL] protected RPC resumed instruction fault at page boundary\nscenario/reason: ");
#else
  bp_print_string("[BSG-FAIL] protected RPC resident thread resume\nscenario/reason: ");
#endif
  bp_hprint_uint64(scenario);
  bp_hprint_uint64(reason);
  bp_print_string("\nshared diagnostics: ");
  for (unsigned i = 0; i < 21; i++)
    bp_hprint_uint64(shared_page[i]);
  bp_print_string("\nunexpected cause/PC/tval: ");
  bp_hprint_uint64(unexpected_mcause);
  bp_hprint_uint64(unexpected_mepc);
  bp_hprint_uint64(unexpected_mtval);
  bp_print_string("\n");
  bp_finish(1);
  for (;;)
    ;
}

static void __attribute__((noreturn)) enter_caller(void)
{
  __asm__ volatile(
    "csrw satp, %0\nsfence.vma\ncsrw mepc, %1\n"
    "csrr t0, mstatus\nli t1, 0x1800\nnot t1, t1\nand t0, t0, t1\n"
    "csrw mstatus, t0\nli sp, 0x60ff0\nmret\n"
    : : "r"(caller_satp_value), "r"(CALLER_ENTRY_VA)
    : "t0", "t1", "memory");
  __builtin_unreachable();
}

static void prepare_scenario(uint64_t token, uint64_t old_token)
{
  for (unsigned i = 0; i < 21; i++)
    shared_page[i] = 0;
  shared_page[shared_token] = token;
  shared_page[shared_old_token] = old_token;
#ifdef RPC_THREAD_RESUME_PAGEFAULT_TEST
  shared_page[shared_fault_mode] = 1;
#else
  shared_page[shared_fault_mode] = scenario == 2;
#endif

  const uint64_t entry = SERVER_ENTRY_VA
    + physical_address(server_service) - physical_address(server_entry);
  if (rpc_install_descriptor(token, entry) != BP_RPC_CONTROL_OK)
    fail(0x301);
  if (rpc_query(token) != BP_RPC_CONTROL_OK)
    fail(0x302);
  if (old_token != 0 && rpc_query(old_token) != BP_RPC_CONTROL_STALE)
    fail(0x303);
  uint64_t status;
  (void)rpc_fault_read(token, BP_RPC_FAULT_CAUSE, &status);
  if (status != BP_RPC_CONTROL_INVALID)
    fail(0x304);
}

static void __attribute__((used, noinline, noreturn)) machine_finish(void)
{
  const uint64_t token = scenario + 1;
  if (unexpected_mcause != 0 || shared_page[shared_verdict] != 1
      || shared_page[shared_server_failure] != 0
      || shared_page[shared_bootstraps] != 1
      || shared_page[shared_effects] != EXPECTED_EFFECTS
      || shared_page[shared_retained_state] != EXPECTED_RETAINED_STATE
      || caller_private[0] != CALLER_PRIVATE_VALUE
      || server_private[0] != SERVER_PRIVATE_VALUE
      || server_stack[(0xfd0 / 8)] != UINT64_C(0x444))
    fail(0x401);

#ifdef RPC_THREAD_RESUME_PAGEFAULT_TEST
  const int expect_fault = 1;
#else
  const int expect_fault = scenario == 2;
#endif
  if (expect_fault) {
    uint64_t cause_status, pc_status, tval_status;
    const uint64_t cause = rpc_fault_read(token, BP_RPC_FAULT_CAUSE,
                                           &cause_status);
    const uint64_t pc = rpc_fault_read(token, BP_RPC_FAULT_PC, &pc_status);
    const uint64_t tval = rpc_fault_read(token, BP_RPC_FAULT_TVAL,
                                          &tval_status);
#ifdef RPC_THREAD_RESUME_PAGEFAULT_TEST
    const uint64_t expected_cause = 12;
    const uint64_t expected_pc = SERVER_ENTRY_VA + 4096;
    const uint64_t expected_tval = expected_pc;
#else
    const uint64_t expected_cause = 2;
    const uint64_t expected_pc = SERVER_ENTRY_VA
      + physical_address(server_fault_instruction)
      - physical_address(server_entry);
    const uint64_t expected_tval = 0;
#endif
    if (rpc_query(token) != BP_RPC_CONTROL_FAULTED
        || cause_status != BP_RPC_CONTROL_OK || cause != expected_cause
        || pc_status != BP_RPC_CONTROL_OK || pc != expected_pc
        || tval_status != BP_RPC_CONTROL_OK || tval != expected_tval
        || shared_page[shared_retry_outcome] != BP_RPC_OUTCOME_REVOKED)
      fail(0x402);
    observed_fault_pc = pc;
  } else if (rpc_query(token) != BP_RPC_CONTROL_OK) {
    fail(0x403);
  }

  if (rpc_revoke(token) != BP_RPC_CONTROL_OK
      || rpc_query(token) != BP_RPC_CONTROL_STALE)
    fail(0x404);
  verified_generations |= 1u << scenario;
  scenario++;
  if (scenario < 4) {
    prepare_scenario(scenario + 1, token);
    enter_caller();
  }
  if (verified_generations != 15 || observed_fault_pc == 0)
    fail(0x405);

  bp_print_string("Thread resume generations verified: ");
  bp_hprint_uint64(verified_generations);
#ifdef RPC_THREAD_RESUME_PAGEFAULT_TEST
  bp_print_string("\nResumed instruction-page fault PC: ");
  bp_hprint_uint64(observed_fault_pc);
  bp_print_string("\n[BSG-PASS] protected RPC resumed instruction fault at page boundary\n");
#else
  bp_print_string("\nResumed illegal-instruction fault PC: ");
  bp_hprint_uint64(observed_fault_pc);
  bp_print_string("\n[BSG-PASS] protected RPC resident thread resume, retained state and lifecycle\n");
#endif
  bp_finish(0);
  for (;;)
    ;
}

static void __attribute__((naked, aligned(4))) machine_trap_entry(void)
{
  __asm__ volatile(
    ".option push\n.option norvc\n"
    "csrr t0, mcause\nli t1, 8\nbeq t0, t1, 1f\n"
    "la t1, unexpected_mcause\nsd t0, 0(t1)\n"
    "csrr t0, mepc\nla t1, unexpected_mepc\nsd t0, 0(t1)\n"
    "csrr t0, mtval\nla t1, unexpected_mtval\nsd t0, 0(t1)\n"
    "1: csrr t0, mstatus\nli t1, 0x1800\nor t0, t0, t1\ncsrw mstatus, t0\n"
    "la t0, monitor_sp\nld sp, 0(t0)\n"
    "la t0, machine_finish\ncsrw mepc, t0\nmret\n"
    ".option pop\n"
  );
}

int main(void)
{
  const uint64_t rx = PTE_V | PTE_R | PTE_X | PTE_U | PTE_A;
  const uint64_t rw = PTE_V | PTE_R | PTE_W | PTE_U | PTE_A | PTE_D;

#ifndef BP_FPGA_PROGRAM
  __asm__ volatile(
    "csrr t0, dcsr\nori t0, t0, 3\ncsrw dcsr, t0\n"
    "la t0, 1f\ncsrw dpc, t0\ndret\n1:"
    : : : "t0", "memory");
#endif

  /* Every executed instruction is in its mapped page. The page-fault variant
   * deliberately emits its post-reply continuation in a second unmapped page. */
  if ((physical_address(caller_entry) & 4095) != 0
      || (physical_address(server_entry) & 4095) != 0
      || physical_address(caller_code_end) <= physical_address(caller_entry)
      || physical_address(caller_code_end) - physical_address(caller_entry) > 4096
      || physical_address(server_code_end) <= physical_address(server_entry)
#ifdef RPC_THREAD_RESUME_PAGEFAULT_TEST
      || physical_address(server_service) != physical_address(server_entry)
      || physical_address(server_first_reply_instruction)
           - physical_address(server_entry) != 4092
      || physical_address(server_fault_instruction)
           - physical_address(server_entry) != 4096
      || physical_address(server_code_end) - physical_address(server_entry) > 8192
#else
      || physical_address(server_code_end) - physical_address(server_entry) > 4096
#endif
      )
    fail(0x501);

  caller_root[0] = pointer_pte(caller_middle);
  caller_middle[0] = pointer_pte(caller_leaf);
  server_root[0] = pointer_pte(server_middle);
  server_middle[0] = pointer_pte(server_leaf);
  map_low_page(caller_leaf, CALLER_ENTRY_VA, caller_entry, rx);
  map_low_page(caller_leaf, PRIVATE_VA, caller_private, rw);
  map_low_page(caller_leaf, SHARED_VA, shared_page, rw);
  map_low_page(caller_leaf, STACK_VA, caller_stack, rw);
  map_low_page(server_leaf, SERVER_ENTRY_VA, server_entry, rx);
  map_low_page(server_leaf, PRIVATE_VA, server_private, rw);
  map_low_page(server_leaf, SHARED_VA, shared_page, rw);
  map_low_page(server_leaf, STACK_VA, server_stack, rw);
#ifdef RPC_THREAD_RESUME_PAGEFAULT_TEST
  if (server_leaf[((SERVER_ENTRY_VA + 4096) >> 12) & UINT64_C(0x1ff)] != 0)
    fail(0x502);
#endif

  caller_satp_value = SV39_MODE | (UINT64_C(2) << SATP_ASID_SHIFT)
    | (physical_address(caller_root) >> 12);
  server_satp_value = SV39_MODE | (UINT64_C(3) << SATP_ASID_SHIFT)
    | (physical_address(server_root) >> 12);
  __asm__ volatile("mv %0, sp" : "=r"(monitor_sp));
  __asm__ volatile("csrw medeleg, zero\ncsrw mideleg, zero" : : : "memory");
  __asm__ volatile("csrw mtvec, %0" : :
                     "r"((uint64_t)machine_trap_entry) : "memory");
  prepare_scenario(1, 0);
  enter_caller();
}
