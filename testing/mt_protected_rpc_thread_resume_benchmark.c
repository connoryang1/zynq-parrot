/*
 * Compare fixed-entry and retained-thread protected calls in one ABBA image.
 * The real client/router, hardware backend, server runtime, dispatcher, and
 * buffer resolver execute an unchanged 1024-byte, two-memchr search operation.
 * Distinct Sv39 roots identity-map the shared ELF/data with U RWX permissions:
 * this is a complete-operation mechanism benchmark, not an isolation proof or
 * a measurement of seL4 scheduling, process construction, or binding costs.
 * Bootstrap is retained explicitly; no warm-up operation is discarded.
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sel4/sel4.h>

#include "bp_utils.h"
#include "../sel4/include/protected_rpc.h"
#include "../sel4/internal/blackparrot_rpc_abi.h"
#include "../sel4/internal/protected_rpc_backend.h"
#include "../sel4/internal/protected_rpc_blackparrot.h"

#if BP_NUM_THREADS != 2 || (BP_NUM_CONTEXTS != 4 && BP_NUM_CONTEXTS != 10)
#error "The thread-resume benchmark requires two resident slots and four or ten contexts"
#endif

#ifndef BP_THREAD_RESUME_SAMPLES
#define BP_THREAD_RESUME_SAMPLES 7
#endif
#if BP_THREAD_RESUME_SAMPLES < 1 || BP_THREAD_RESUME_SAMPLES > 1023
#error "BP_THREAD_RESUME_SAMPLES must select 1 through 1023 recurring operations"
#endif

#define BENCH_SLOTS 4u
#define BENCH_CALLS (BP_THREAD_RESUME_SAMPLES + 1u)
#define SEARCH_BYTES 1024u
#define SEARCH_NEEDLE 'z'
#define ENDPOINT_NAME UINT64_C(0x71)
#define REGION_NAME UINT64_C(0x72)
#define CALLER_BADGE UINT64_C(0x5e1a)
#define SV39_MODE (UINT64_C(8) << 60)
#define SATP_ASID_SHIFT 44
#define IDENTITY_BASE UINT64_C(0x80000000)
#define IDENTITY_BYTES UINT64_C(0x40000000)

typedef struct {
  uint64_t total;
  uint64_t pre;
  uint64_t service;
  uint64_t post;
} sample_t;

static uint64_t caller_root[512] __attribute__((aligned(4096)));
static uint64_t server_root[512] __attribute__((aligned(4096)));
static uint64_t caller_stack[2048] __attribute__((aligned(4096)));
static uint64_t server_stack[2048] __attribute__((aligned(4096)));
static unsigned char search_page[4096] __attribute__((aligned(4096)));
static volatile sample_t samples[BENCH_SLOTS][BENCH_CALLS];
static uint64_t caller_satp_value;
static uint64_t server_satp_value;
static uint64_t monitor_sp __attribute__((used));
static volatile unsigned active_slot;
static volatile uint64_t caller_verdict;
static volatile uint64_t completed_calls;
static volatile uint64_t failed_sample;
static volatile uint64_t failure_detail[8];
static volatile uint64_t unexpected_mcause;
static volatile uint64_t unexpected_mepc;
static volatile uint64_t unexpected_mtval;
static volatile uint64_t unexpected_software_calls;
static const unsigned resume_modes[BENCH_SLOTS] = {0, 1, 1, 0};
static const uint64_t expected_badge = CALLER_BADGE;
static const protected_rpc_endpoint_t endpoint = {.opaque = ENDPOINT_NAME};

/* Link the actual seL4 dispatcher/resolver translation unit using its mock
 * header. Forced-hardware calls must never execute any of these syscall
 * stubs; the count is independently checked after every mode. */
seL4_Word mock_sel4_mrs[16];
seL4_CPtr mock_sel4_caps[4];

seL4_MessageInfo_t seL4_Call(seL4_CPtr target, seL4_MessageInfo_t info)
{
  (void)target;
  (void)info;
  unexpected_software_calls++;
  return seL4_MessageInfo_new(PROTECTED_RPC_BACKEND_ERROR, 0, 0, 0);
}

seL4_MessageInfo_t seL4_Recv(seL4_CPtr target, seL4_Word *badge)
{
  (void)target;
  if (badge != NULL)
    *badge = 0;
  unexpected_software_calls++;
  return seL4_MessageInfo_new(PROTECTED_RPC_BACKEND_ERROR, 0, 0, 0);
}

void seL4_Reply(seL4_MessageInfo_t info)
{
  (void)info;
  unexpected_software_calls++;
}

seL4_MessageInfo_t seL4_ReplyRecv(seL4_CPtr target,
                                 seL4_MessageInfo_t info,
                                 seL4_Word *badge)
{
  (void)info;
  return seL4_Recv(target, badge);
}

static inline uint64_t read_cycles(void)
{
  uint64_t value;
  /* Physical, core-wide time survives the caller/server context transition. */
  __asm__ volatile("csrr %0, 0xcc0" : "=r"(value) : : "memory");
  return value;
}

#ifdef BP_RPC_CURSOR_BENCH
#include "rpc_cursor/target.h"
#endif

static protected_rpc_status_t bounded_search(
    const protected_rpc_call_context_t *context,
    const protected_rpc_message_t *request,
    protected_rpc_message_t *reply,
    void *cookie)
{
  if (context == NULL
      || (cookie != NULL
          && protected_rpc_caller_badge(context) != *(const uint64_t *)cookie))
    return PROTECTED_RPC_DENIED;

  const uint64_t service_entry_cycles = read_cycles();
  protected_rpc_buffer_ref_t ref;
  protected_rpc_buffer_view_t view;
  if (request->length != 4
      || !protected_rpc_decode_buffer(request, 0, &ref)
      || request->words[3] > UINT8_MAX)
    return PROTECTED_RPC_INVALID_ARGUMENT;
  protected_rpc_status_t status = protected_rpc_resolve_buffer(
    context, ref, PROTECTED_RPC_ACCESS_READ, &view);
  if (status != PROTECTED_RPC_OK)
    return status;

  const unsigned char *bytes = view.data;
  const unsigned char *match = memchr(bytes, (int)request->words[3],
                                      (size_t)view.length);
  const unsigned char *terminator = memchr(bytes, 0, (size_t)view.length);
  reply->length = 4;
  reply->words[0] = match == NULL ? view.length : (uint64_t)(match - bytes);
  reply->words[1] = terminator == NULL ? view.length
                                      : (uint64_t)(terminator - bytes);
  reply->words[2] = service_entry_cycles;
  reply->words[3] = read_cycles();
  return PROTECTED_RPC_OK;
}

static const protected_rpc_region_binding_t region = {
  .region = {.opaque = REGION_NAME},
  .local_base = search_page,
  .size = sizeof(search_page),
  .access = PROTECTED_RPC_ACCESS_READ,
};

static const protected_rpc_server_config_t server_config = {
  .handler = bounded_search,
  .cookie = (void *)&expected_badge,
  .regions = &region,
  .region_count = 1,
};

static inline uint64_t physical_address(const void *ptr)
{
  return (uint64_t)ptr & UINT64_C(0xffffffff);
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

static uint64_t rpc_install_descriptor(
    uint64_t token, const protected_rpc_blackparrot_server_runtime_t *runtime)
{
  uint64_t status = 0;
  status |= rpc_stage(BP_RPC_FIELD_TOKEN, token);
  status |= rpc_stage(BP_RPC_FIELD_CALLER_SATP, caller_satp_value);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_SATP, server_satp_value);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_ENTRY, runtime->server_entry);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_SP,
                       physical_address(server_stack + 2048));
  status |= rpc_stage(BP_RPC_FIELD_SERVER_GP, runtime->server_gp);
  status |= rpc_stage(BP_RPC_FIELD_SERVER_TP, runtime->server_tp);
  status |= rpc_stage(BP_RPC_FIELD_CALLER_BADGE, CALLER_BADGE);
  const uint64_t config = resume_modes[active_slot]
    ? bp_rpc_config_word_v3(4, 4, 0, 1)
    : bp_rpc_config_word_v2(4, 4, 0, 1);
  status |= rpc_stage(BP_RPC_FIELD_CONFIG, config);
  if (status != BP_RPC_CONTROL_OK)
    return status;

  for (unsigned component = 0; component < BP_RPC_PREPARE_COMPONENTS;
       component++) {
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

static void __attribute__((noreturn, noinline)) caller_exit(void)
{
  __asm__ volatile("ecall\n1: j 1b" : : : "memory");
  __builtin_unreachable();
}

static void __attribute__((noreturn, noinline, used)) caller_entry(void)
{
  const unsigned slot = active_slot;
  protected_rpc_message_t request = {0};
  const protected_rpc_buffer_ref_t ref = {
    .region = {.opaque = REGION_NAME}, .offset = 0, .length = SEARCH_BYTES,
  };
  const protected_rpc_call_options_t options = {
    .route = PROTECTED_RPC_ROUTE_HARDWARE,
  };
#ifdef BP_RPC_CURSOR_BENCH
  request.length = 1;
  request.words[0] = 1;
#else
  if (slot >= BENCH_SLOTS || !protected_rpc_encode_buffer(&request, 0, ref)) {
    caller_verdict = 0x101;
    caller_exit();
  }
  request.length = 4;
  request.words[3] = SEARCH_NEEDLE;
#endif

  for (unsigned sample = 0; sample < BENCH_CALLS; sample++) {
    protected_rpc_call_result_t result;
    const uint64_t start = read_cycles();
    const protected_rpc_status_t status = protected_rpc_call(
      endpoint, &request, &options, &result);
    const uint64_t end = read_cycles();
    const uint64_t service_start = result.reply.words[2];
    const uint64_t service_end = result.reply.words[3];
    if (status != PROTECTED_RPC_OK || result.status != PROTECTED_RPC_OK
        || result.path != PROTECTED_RPC_PATH_HARDWARE
        || result.reply.length != 4
#ifdef BP_RPC_CURSOR_BENCH
        || result.reply.words[0] != (sample < CURSOR_KEYS)
        || result.reply.words[1] != (sample < CURSOR_KEYS ? sample * sample + 3u * sample : 0)
#else
        || result.reply.words[0] != SEARCH_BYTES - 1
        || result.reply.words[1] != SEARCH_BYTES
#endif
        || !(start < service_start && service_start < service_end
             && service_end < end)) {
      failed_sample = sample;
      failure_detail[0] = status;
      failure_detail[1] = result.path;
      failure_detail[2] = result.reply.length;
      failure_detail[3] = result.reply.words[0];
      failure_detail[4] = result.reply.words[1];
      failure_detail[5] = start;
      failure_detail[6] = service_start;
      failure_detail[7] = service_end;
      caller_verdict = 0x102;
      caller_exit();
    }

    samples[slot][sample].total = end - start;
    samples[slot][sample].pre = service_start - start;
    samples[slot][sample].service = service_end - service_start;
    samples[slot][sample].post = end - service_end;
    completed_calls++;
  }
  caller_verdict = 1;
  caller_exit();
}

static void print_decimal(uint64_t value)
{
  char digits[20];
  unsigned count = 0;
  do {
    digits[count++] = (char)('0' + value % 10);
    value /= 10;
  } while (value != 0);
  while (count != 0)
    bp_cprint(digits[--count]);
}

static void __attribute__((noreturn)) fail(uint64_t reason)
{
  bp_print_string("[BSG-FAIL] protected RPC thread-resume complete-operation benchmark\n");
  bp_print_string("slot/reason/verdict/sample: ");
  bp_hprint_uint64(active_slot);
  bp_hprint_uint64(reason);
  bp_hprint_uint64(caller_verdict);
  bp_hprint_uint64(failed_sample);
  bp_print_string("\ndetails: ");
  for (unsigned i = 0; i < 8; i++)
    bp_hprint_uint64(failure_detail[i]);
  bp_print_string("\nunexpected cause/PC/tval/software: ");
  bp_hprint_uint64(unexpected_mcause);
  bp_hprint_uint64(unexpected_mepc);
  bp_hprint_uint64(unexpected_mtval);
  bp_hprint_uint64(unexpected_software_calls);
  bp_print_string("\n");
  bp_finish(1);
}

static void __attribute__((noreturn)) enter_caller(void)
{
  const uint64_t stack_top = physical_address(caller_stack + 2048);
  __asm__ volatile(
    "csrw satp, %0\nsfence.vma\ncsrw mepc, %1\n"
    "csrr t0, mstatus\nli t1, 0x1800\nnot t1, t1\nand t0, t0, t1\n"
    "csrw mstatus, t0\nmv sp, %2\nmret\n"
    : : "r"(caller_satp_value), "r"(physical_address(caller_entry)),
        "r"(stack_top)
    : "t0", "t1", "memory");
  __builtin_unreachable();
}

static void prepare_mode(void)
{
  protected_rpc_blackparrot_server_runtime_t runtime = {0};
  const unsigned resume = resume_modes[active_slot];
  const protected_rpc_status_t status = resume
    ? protected_rpc_blackparrot_server_prepare_thread(&server_config, &runtime)
    : protected_rpc_blackparrot_server_prepare(&server_config, &runtime);
#ifdef BP_RPC_CURSOR_BENCH
  fixed_cursor = (struct rpc_cursor){.leaf = cursor_leaves};
  runtime.server_entry = physical_address(resume ? cursor_resumed_entry : cursor_fixed_entry);
#endif
  const uint32_t expected_flags = resume
    ? PROTECTED_RPC_BLACKPARROT_BIND_THREAD_RESUME : 0;
  failure_detail[0] = runtime.server_entry;
  failure_detail[1] = runtime.server_gp;
  failure_detail[2] = runtime.server_tp;
  failure_detail[3] = runtime.binding_flags;
  if (status != PROTECTED_RPC_OK || runtime.binding_flags != expected_flags)
    fail(0x201);
  const uint64_t token = active_slot + 1;
  const uint64_t install_status = rpc_install_descriptor(token, &runtime);
  failure_detail[4] = install_status;
  if (install_status != BP_RPC_CONTROL_OK || rpc_query(token) != BP_RPC_CONTROL_OK)
    fail(0x202);
  if (protected_rpc_blackparrot_attach(endpoint, token) != PROTECTED_RPC_OK)
    fail(0x203);
  caller_verdict = 0;
  completed_calls = 0;
  failed_sample = 0;
}

static void print_mode(unsigned slot)
{
  uint64_t total = 0;
  for (unsigned sample = 0; sample < BENCH_CALLS; sample++)
    total += samples[slot][sample].total;
  bp_print_string("BP_RPC_THREAD_RAW slot=");
  print_decimal(slot);
  bp_print_string(resume_modes[slot] ? " mode=resume" : " mode=fixed");
  bp_print_string(" calls=");
  print_decimal(BENCH_CALLS);
  bp_print_string(" bootstrap=0 recurring=");
  print_decimal(BP_THREAD_RESUME_SAMPLES);
  bp_print_string(" total_cycles=");
  print_decimal(total);
  bp_print_string(" samples=");
  for (unsigned sample = 0; sample < BENCH_CALLS; sample++) {
    if (sample != 0)
      bp_cprint(',');
    print_decimal(samples[slot][sample].total);
    bp_cprint(':');
    print_decimal(samples[slot][sample].pre);
    bp_cprint(':');
    print_decimal(samples[slot][sample].service);
    bp_cprint(':');
    print_decimal(samples[slot][sample].post);
  }
  bp_print_string("\n");
}

static void __attribute__((used, noinline, noreturn)) machine_finish(void)
{
  const unsigned slot = active_slot;
  const uint64_t token = slot + 1;
  if (slot >= BENCH_SLOTS || unexpected_mcause != 0
      || unexpected_software_calls != 0 || caller_verdict != 1
      || completed_calls != BENCH_CALLS)
    fail(0x301);
  for (unsigned sample = 0; sample < BENCH_CALLS; sample++) {
    if (samples[slot][sample].pre == 0 || samples[slot][sample].service == 0
        || samples[slot][sample].post == 0
        || samples[slot][sample].total != samples[slot][sample].pre
             + samples[slot][sample].service + samples[slot][sample].post)
      fail(0x302);
  }
  if (rpc_query(token) != BP_RPC_CONTROL_OK
      || rpc_revoke(token) != BP_RPC_CONTROL_OK
      || rpc_query(token) != BP_RPC_CONTROL_STALE
      || protected_rpc_blackparrot_detach(endpoint) != PROTECTED_RPC_OK)
    fail(0x303);

  /* Emit rows only after all timed operations in all four modes. */
  active_slot++;
  if (active_slot < BENCH_SLOTS) {
    prepare_mode();
    enter_caller();
  }
#ifdef BP_RPC_CURSOR_BENCH
  bp_print_string("BP_RPC_CURSOR_BENCH order=FIXED/RESUME/RESUME/FIXED keys=136 ");
#else
  bp_print_string("BP_RPC_THREAD_BENCH order=FIXED/RESUME/RESUME/FIXED bytes=1024 ");
#endif
  bp_print_string("timebase=physical-cc0 lifecycle=excluded isolation=not-tested\n");
  for (unsigned row = 0; row < BENCH_SLOTS; row++)
    print_mode(row);
  bp_print_string("[BSG-PASS] protected RPC same-image complete-operation thread-resume benchmark\n");
  bp_finish(0);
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
#ifndef BP_FPGA_PROGRAM
  __asm__ volatile(
    "csrr t0, dcsr\nori t0, t0, 3\ncsrw dcsr, t0\n"
    "la t0, 1f\ncsrw dpc, t0\ndret\n1:"
    : : : "t0", "memory");
#endif

  /* Both positive Sv39 views intentionally map the same 1 GiB physical leaf.
   * The distinct roots and ASIDs exercise RPC's address-space transition;
   * permissions/content separation is qualified by the functional fixture. */
  const uint64_t leaf = ((IDENTITY_BASE >> 12) << 10)
    | PTE_V | PTE_R | PTE_W | PTE_X | PTE_U | PTE_A | PTE_D;
  caller_root[2] = leaf;
  server_root[2] = leaf;
  caller_satp_value = SV39_MODE | (UINT64_C(2) << SATP_ASID_SHIFT)
    | (physical_address(caller_root) >> 12);
  server_satp_value = SV39_MODE | (UINT64_C(3) << SATP_ASID_SHIFT)
    | (physical_address(server_root) >> 12);
  if (physical_address(caller_root) == physical_address(server_root)
      || physical_address(caller_entry) < IDENTITY_BASE
      || physical_address(caller_entry) >= IDENTITY_BASE + IDENTITY_BYTES
      || physical_address(caller_stack + 2048) >= IDENTITY_BASE + IDENTITY_BYTES
      || physical_address(server_stack + 2048) >= IDENTITY_BASE + IDENTITY_BYTES)
    fail(0x401);
#ifdef BP_RPC_CURSOR_BENCH
  cursor_init();
#endif
  memset(search_page, 'a', SEARCH_BYTES);
  search_page[SEARCH_BYTES - 1] = SEARCH_NEEDLE;
  __asm__ volatile("mv %0, sp" : "=r"(monitor_sp));
  __asm__ volatile("csrw medeleg, zero\ncsrw mideleg, zero" : : : "memory");
  __asm__ volatile("csrw mtvec, %0" : :
                     "r"((uint64_t)machine_trap_entry) : "memory");
  prepare_mode();
  enter_caller();
}
