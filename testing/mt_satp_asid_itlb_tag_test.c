/*
 * ITLB ASID tagging across ordinary (kernel-style) address-space switches.
 *
 * Two U-mode address spaces A and B carry different hardware ASID tags and
 * map DIFFERENT physical code pages at the SAME virtual page 0x10000. An
 * M-mode scheduler switches between them on every ecall by writing satp
 * WITHOUT sfence.vma (an ASID-tagged, flush-free switch, as an OS that reuses
 * ASIDs does) and returns with mret. Each space's code increments its own
 * slot of its private page at 0x40000: A's code slot 0, B's code slot 1.
 * If the instruction TLB matched a translation from the other space, a space
 * would execute the other space's code and increment the wrong slot.
 */

#include <stdint.h>

#include "bp_utils.h"

#ifndef TAG_SWITCHES
#define TAG_SWITCHES 200
#endif

#define MSTATUS_MPP_MASK (UINT64_C(3) << 11)
#define SV39_MODE        (UINT64_C(8) << 60)
#define SATP_ASID_SHIFT  44
#define CODE_VA          UINT64_C(0x10000)
#define PRIVATE_VA       UINT64_C(0x40000)

static uint64_t a_root[512] __attribute__((aligned(4096)));
static uint64_t a_middle[512] __attribute__((aligned(4096)));
static uint64_t a_leaf[512] __attribute__((aligned(4096)));
static uint64_t b_root[512] __attribute__((aligned(4096)));
static uint64_t b_middle[512] __attribute__((aligned(4096)));
static uint64_t b_leaf[512] __attribute__((aligned(4096)));
static uint64_t a_private[512] __attribute__((aligned(4096)));
static uint64_t b_private[512] __attribute__((aligned(4096)));

uint64_t tag_satp[2] __attribute__((used));
uint64_t tag_pc[2] __attribute__((used));
uint64_t tag_current __attribute__((used));
uint64_t tag_switches __attribute__((used));
uint64_t tag_monitor_sp __attribute__((used));
volatile uint64_t tag_unexpected_mcause __attribute__((used));
volatile uint64_t tag_unexpected_mepc __attribute__((used));
extern char tag_a_code[];
extern char tag_b_code[];

/* Identical instruction layout; only the slot offset differs (0 vs 8). */
__asm__(
  ".section .text.tag_pages,\"ax\",@progbits\n"
  ".option push\n.option norvc\n"
  ".balign 4096\n.global tag_a_code\ntag_a_code:\n"
  "1: li t0, 0x40000\nld t1, 0(t0)\naddi t1, t1, 1\nsd t1, 0(t0)\necall\nj 1b\n"
  ".balign 4096\n.global tag_b_code\ntag_b_code:\n"
  "1: li t0, 0x40000\nld t1, 8(t0)\naddi t1, t1, 1\nsd t1, 8(t0)\necall\nj 1b\n"
  ".balign 4096\n"
  ".option pop\n.text\n");

static inline uint64_t physical_address(const void *ptr)
{
  return (uint64_t)ptr & UINT64_C(0xffffffff);
}

static inline uint64_t pointer_pte(const void *ptr)
{
  return ((physical_address(ptr) >> 12) << 10) | PTE_V;
}

static void map_low_page(uint64_t *leaf, uint64_t va, const void *pa, uint64_t flags)
{
  leaf[(va >> 12) & UINT64_C(0x1ff)] = ((physical_address(pa) >> 12) << 10) | flags;
}

static void __attribute__((used, noinline, noreturn)) tag_finish(void)
{
  const uint64_t half = TAG_SWITCHES / 2;
  bp_print_string("itlb tag A own/foreign B own/foreign switches mcause: ");
  bp_hprint_uint64(a_private[0]);
  bp_hprint_uint64(a_private[1]);
  bp_hprint_uint64(b_private[1]);
  bp_hprint_uint64(b_private[0]);
  bp_hprint_uint64(tag_switches);
  bp_hprint_uint64(tag_unexpected_mcause);
  bp_print_string("\n");
  const int pass = a_private[0] >= half && b_private[1] >= half - 1
                   && a_private[1] == 0 && b_private[0] == 0
                   && tag_unexpected_mcause == 0;
  if (pass) {
    bp_print_string("[BSG-PASS] ITLB ASID tags isolate flush-free satp switches\n");
    bp_finish(0);
  }
  bp_print_string("[BSG-FAIL] ITLB ASID tag alias across flush-free satp switch\n");
  bp_finish(1);
  for (;;)
    ;
}

/* ecall from U: save the resume PC, switch satp (no sfence), resume the
 * other space. Any other trap is recorded and ends the test. */
static void __attribute__((naked, aligned(4))) tag_trap_entry(void)
{
  __asm__ volatile(
    ".option push\n.option norvc\n"
    "csrr t0, mcause\nli t1, 8\nbne t0, t1, 9f\n"
    "la t2, tag_current\nld t3, 0(t2)\n"
    "csrr t0, mepc\naddi t0, t0, 4\n"
    "la t4, tag_pc\nslli t5, t3, 3\nadd t5, t4, t5\nsd t0, 0(t5)\n"
    "la t5, tag_switches\nld t6, 0(t5)\naddi t6, t6, 1\nsd t6, 0(t5)\n"
    "li t1, " "%[n]" "\nbgeu t6, t1, 8f\n"
    "xori t3, t3, 1\nsd t3, 0(t2)\n"
    "la t4, tag_satp\nslli t5, t3, 3\nadd t5, t4, t5\nld t0, 0(t5)\ncsrw satp, t0\n"
    "la t4, tag_pc\nslli t5, t3, 3\nadd t5, t4, t5\nld t0, 0(t5)\ncsrw mepc, t0\n"
    "mret\n"
    "9: la t1, tag_unexpected_mcause\nsd t0, 0(t1)\n"
    "csrr t0, mepc\nla t1, tag_unexpected_mepc\nsd t0, 0(t1)\n"
    "8: csrr t0, mstatus\nli t1, 0x1800\nor t0, t0, t1\ncsrw mstatus, t0\n"
    "la t0, tag_monitor_sp\nld sp, 0(t0)\n"
    "la t0, tag_finish\ncsrw mepc, t0\nmret\n"
    ".option pop\n"
    : : [n] "i"(TAG_SWITCHES));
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

  a_root[0] = pointer_pte(a_middle);
  a_middle[0] = pointer_pte(a_leaf);
  b_root[0] = pointer_pte(b_middle);
  b_middle[0] = pointer_pte(b_leaf);
  map_low_page(a_leaf, CODE_VA, tag_a_code, rx);
  map_low_page(b_leaf, CODE_VA, tag_b_code, rx);
  map_low_page(a_leaf, PRIVATE_VA, a_private, rw);
  map_low_page(b_leaf, PRIVATE_VA, b_private, rw);
  for (int i = 0; i < 8; i++) {
    a_private[i] = 0;
    b_private[i] = 0;
  }
  /* Hardware ASID tags 0 and 1 (implemented width is at least 1). */
  tag_satp[0] = SV39_MODE | (UINT64_C(0) << SATP_ASID_SHIFT) | (physical_address(a_root) >> 12);
  tag_satp[1] = SV39_MODE | (UINT64_C(1) << SATP_ASID_SHIFT) | (physical_address(b_root) >> 12);
  tag_pc[0] = CODE_VA;
  tag_pc[1] = CODE_VA;
  tag_current = 0;
  tag_switches = 0;
  tag_unexpected_mcause = 0;
  __asm__ volatile("mv %0, sp" : "=r"(tag_monitor_sp));
  __asm__ volatile("csrw medeleg, zero\ncsrw mideleg, zero" ::: "memory");
  __asm__ volatile("csrw mtvec, %0" : : "r"((uint64_t)tag_trap_entry) : "memory");
  /* One full flush at setup only. */
  __asm__ volatile("csrw satp, %0\nsfence.vma" : : "r"(tag_satp[0]) : "memory");
  __asm__ volatile("csrw mepc, %0" : : "r"(CODE_VA) : "memory");
  __asm__ volatile("csrr %0, mstatus" : "=r"(status));
  status &= ~MSTATUS_MPP_MASK;
  __asm__ volatile("csrw mstatus, %0" : : "r"(status) : "memory");
  __asm__ volatile("mret" : : : "memory");
  __builtin_unreachable();
}
