/*
 * Exercise the backend-neutral protected-RPC API through ordinary seL4 IPC.
 * The same handler body is intended to be reused by the hardware backend.
 */

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sel4/sel4.h>
#include <sel4utils/process.h>
#include <vka/capops.h>
#include <vka/object.h>
#include <vspace/vspace.h>

#include "protected_rpc.h"
#include "protected_rpc_runtime.h"
#include "sel4_rpc_search_service.h"
#ifdef CONFIG_PLAT_BLACKPARROT
#include "blackparrot_rpc_abi.h"
#include "protected_rpc_blackparrot.h"
#endif
#include "../helpers.h"

#define ADAPTER_WARMUP_CALLS SEL4_RPC_SEARCH_WARMUP_CALLS
#define ADAPTER_MEASURED_CALLS SEL4_RPC_SEARCH_MEASURED_CALLS
#define ADAPTER_BP_SOFTWARE_CALLS SEL4_RPC_SEARCH_MEASURED_CALLS
#define ADAPTER_DISTRIBUTION_CALLS SEL4_RPC_SEARCH_DISTRIBUTION_CALLS
#define ADAPTER_L1D_COLD_CALLS SEL4_RPC_SEARCH_L1D_COLD_CALLS
#define ADAPTER_HIERARCHY_COLD_CALLS SEL4_RPC_SEARCH_HIERARCHY_COLD_CALLS
#define ADAPTER_BP_FALLBACK_CALLS SEL4_RPC_SEARCH_FALLBACK_CALLS
#define ADAPTER_NOTIFICATION_CALLS SEL4_RPC_SEARCH_MEASURED_CALLS
#define ADAPTER_VALID_CALLS (ADAPTER_WARMUP_CALLS + ADAPTER_MEASURED_CALLS)
#define ADAPTER_TOTAL_SERVER_CALLS (ADAPTER_VALID_CALLS + 2)
#define ADAPTER_REGION_TOKEN UINT64_C(0xa11ce001)
#define ADAPTER_NULL_CALLS SEL4_RPC_NULL_CALLS
#define ADAPTER_SWEEP SEL4_RPC_SWEEP_WORKLOADS
#ifdef CONFIG_PLAT_BLACKPARROT
uint64_t protected_rpc_blackparrot_raw_call(uint64_t words[4], uint64_t length);
uint64_t protected_rpc_blackparrot_raw_call_early_meta(uint64_t words[4], uint64_t length);
extern uint64_t protected_rpc_blackparrot_raw_retries;
#endif
enum { SWEEP_DIRECT, SWEEP_SOFTWARE, SWEEP_HARDWARE, SWEEP_RAW, SWEEP_RAW_EARLY,
       SWEEP_PATHS };
static const char *const sweep_path_names[SWEEP_PATHS] = {
    "in-process", "software", "hardware", "hardware-raw-client",
    "hardware-raw-early-meta"};
static unsigned sweep_failures[SWEEP_PATHS][SEL4_RPC_SWEEP_WORKLOADS];
static const char *const sweep_names[ADAPTER_SWEEP] = {
    "null", "kv-get", "compute16", "compute64", "compute256", "compute1024",
    "compute4096", "btree-get"};
static uint64_t sweep_samples[SWEEP_PATHS][ADAPTER_SWEEP][ADAPTER_NULL_CALLS];
#if defined(CONFIG_PLAT_BLACKPARROT) && !defined(CONFIG_BLACKPARROT_RPC_RETARGET)
static uint64_t lean_samples[ADAPTER_SWEEP][ADAPTER_NULL_CALLS];
static unsigned lean_failures[ADAPTER_SWEEP];
#endif

static protected_rpc_message_t sweep_request(unsigned workload, size_t sample)
{
    protected_rpc_message_t request = {0};
    if (workload == 0) {
        request.length = 1;
        request.words[0] = 41;
    } else if (workload == 1 || workload == 7) {
        request.length = 2;
        request.words[0] = workload == 1 ? SEL4_RPC_OP_KV_GET : SEL4_RPC_OP_BTREE_GET;
        request.words[1] = sel4_rpc_kv_key(sample * 37);
    } else {
        request.length = 3;
        request.words[0] = SEL4_RPC_OP_COMPUTE;
        request.words[1] = UINT64_C(16) << (2 * (workload - 2));
    }
    return request;
}

/* Expected first reply word computed in-process, so every path is checked
 * against the same oracle. */
static uint64_t sweep_expect(const protected_rpc_message_t *request)
{
    protected_rpc_message_t reply = {0};
    if (request->length == 1) {
        return request->words[0] + 1;
    }
    if (request->length == 2) {
        (void)sel4_rpc_kv_get(request->words[0], request->words[1], &reply);
        return reply.words[1];
    }
    (void)sel4_rpc_compute(request->words[0], request->words[1], &reply);
    return reply.words[0];
}

static unsigned sweep_reply_index(const protected_rpc_message_t *request)
{
    return request->length == 2 ? 1 : 0;
}
#define ADAPTER_BP_SERVER_IMAGE "sel4-rpc-server"
#define ADAPTER_BP_SERVER_ARGS 7
#define ADAPTER_SOFTWARE_SERVER_ARGS 4
#define ADAPTER_SEARCH_BYTES SEL4_RPC_SEARCH_BYTES
#define ADAPTER_SEARCH_NEEDLE ((seL4_Word)SEL4_RPC_SEARCH_NEEDLE)
#define ADAPTER_CACHE_LINE_BYTES 64u
#define ADAPTER_L2_EVICTION_BYTES (4u * BIT(seL4_PageBits))

static volatile seL4_Word adapter_server_private_counter;
#ifdef CONFIG_PLAT_BLACKPARROT
static unsigned char adapter_l2_eviction[ADAPTER_L2_EVICTION_BYTES]
    __attribute__((aligned(BIT(seL4_PageBits))));
static volatile uint64_t adapter_l2_eviction_sink;
#endif

static inline uint64_t read_cycles(void)
{
    uint64_t value;
#ifdef CONFIG_PLAT_BLACKPARROT
    /* The physical counter is not virtualized across resident contexts. */
    __asm__ volatile("csrr %0, 0xcc0" : "=r"(value) : : "memory");
#else
    __asm__ volatile("rdcycle %0" : "=r"(value) : : "memory");
#endif
    return value;
}

#ifdef CONFIG_PLAT_BLACKPARROT
static inline void flush_l1_data_cache(void)
{
    /* BlackParrot's custom whole-cache flush: write back dirty L1D lines and
     * invalidate every L1D tag. The instruction does not invalidate L1I or
     * the shared lower cache, so results are explicitly L1D-cold/L2-warm. */
    __asm__ volatile(".word 0x0020700f" : : : "memory");
}

static void evict_data_cache_hierarchy(void)
{
    /* This endpoint has a 4 KiB, 2-way, 64-byte-line L2. Four page-aligned
     * pages cover every physical L2 set eight times. Flush before the scan so
     * prior dirty state is below L1, then flush again so neither the workload
     * nor eviction lines remain in L1 when timing begins. */
    flush_l1_data_cache();
    uint64_t sum = adapter_l2_eviction_sink;
    for (size_t offset = 0; offset < ADAPTER_L2_EVICTION_BYTES;
         offset += ADAPTER_CACHE_LINE_BYTES) {
        sum += *(volatile const uint64_t *)&adapter_l2_eviction[offset];
    }
    adapter_l2_eviction_sink = sum;
    flush_l1_data_cache();
}

static protected_rpc_status_t notification_call(
    seL4_CPtr request_notification, seL4_CPtr reply_notification,
    volatile sel4_rpc_notification_mailbox_t *mailbox, uint64_t sequence,
    const protected_rpc_message_t *request, protected_rpc_message_t *reply)
{
    if (!protected_rpc_message_valid(request) || reply == NULL
        || sequence == 0) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    mailbox->request_length = request->length;
    for (size_t word = 0; word < PROTECTED_RPC_MAX_WORDS; word++) {
        mailbox->request_words[word] = request->words[word];
    }
    __atomic_store_n(&mailbox->request_sequence, sequence, __ATOMIC_RELEASE);
    seL4_Signal(request_notification);
    seL4_Wait(reply_notification, NULL);
    if (__atomic_load_n(&mailbox->reply_sequence, __ATOMIC_ACQUIRE)
        != sequence
        || mailbox->reply_length > PROTECTED_RPC_MAX_WORDS
        || mailbox->status > PROTECTED_RPC_BACKEND_ERROR) {
        return PROTECTED_RPC_BACKEND_ERROR;
    }
    reply->length = (uint8_t)mailbox->reply_length;
    for (size_t word = 0; word < PROTECTED_RPC_MAX_WORDS; word++) {
        reply->words[word] = mailbox->reply_words[word];
    }
    return (protected_rpc_status_t)mailbox->status;
}
#endif

static void print_cycle_distribution(const char *path, uint64_t *samples,
                                     size_t count)
{
    for (size_t index = 1; index < count; index++) {
        const uint64_t value = samples[index];
        size_t position = index;
        while (position != 0 && samples[position - 1] > value) {
            samples[position] = samples[position - 1];
            position--;
        }
        samples[position] = value;
    }
    const size_t median_index = count / 2;
    const size_t p95_index = (count * 95 + 99) / 100 - 1;
    printf("SEL4_RPC_DISTRIBUTION path=%s samples=%zu min=%" PRIu64
           " median=%" PRIu64 " p95=%" PRIu64 " max=%" PRIu64 "\n",
           path, count, samples[0], samples[median_index],
           samples[p95_index], samples[count - 1]);
}

static void sort_cycle_samples(uint64_t *samples, size_t count)
{
    for (size_t index = 1; index < count; index++) {
        const uint64_t value = samples[index];
        size_t position = index;
        while (position != 0 && samples[position - 1] > value) {
            samples[position] = samples[position - 1];
            position--;
        }
        samples[position] = value;
    }
}

static void print_cycle_components(const char *path, uint64_t *pre_samples,
                                   uint64_t *service_samples,
                                   uint64_t *post_samples, size_t count)
{
    sort_cycle_samples(pre_samples, count);
    sort_cycle_samples(service_samples, count);
    sort_cycle_samples(post_samples, count);
    printf("SEL4_RPC_COMPONENTS path=%s samples=%zu pre_median=%" PRIu64
           " service_median=%" PRIu64 " post_median=%" PRIu64 "\n",
           path, count, pre_samples[count / 2], service_samples[count / 2],
           post_samples[count / 2]);
}

static int record_cycle_components(
    uint64_t call_start, uint64_t call_end,
    const protected_rpc_message_t *reply, uint64_t *pre,
    uint64_t *service, uint64_t *post)
{
    if (reply == NULL || reply->length != 4
        || reply->words[2] < call_start
        || reply->words[3] < reply->words[2]
        || call_end < reply->words[3]) {
        return 0;
    }
    *pre = reply->words[2] - call_start;
    *service = reply->words[3] - reply->words[2];
    *post = call_end - reply->words[3];
    return 1;
}

static protected_rpc_status_t buffer_service(
    const protected_rpc_call_context_t *context,
    const protected_rpc_message_t *request,
    protected_rpc_message_t *reply,
    void *cookie)
{
    (void)cookie;
    protected_rpc_buffer_ref_t ref;
    protected_rpc_buffer_view_t view;
    if (request->length != 4
        || !protected_rpc_decode_buffer(request, 0, &ref)) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }

    protected_rpc_status_t status = protected_rpc_resolve_buffer(
        context, ref,
        PROTECTED_RPC_ACCESS_READ | PROTECTED_RPC_ACCESS_WRITE, &view);
    if (status != PROTECTED_RPC_OK) {
        return status;
    }
    if (view.length != sizeof(seL4_Word)) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }

    volatile seL4_Word *word = view.data;
    adapter_server_private_counter++;
    *word += request->words[3] + adapter_server_private_counter;
    reply->length = 2;
    reply->words[0] = *word;
    reply->words[1] = adapter_server_private_counter;
    return PROTECTED_RPC_OK;
}

static int adapter_server(seL4_Word endpoint, seL4_Word shared_base,
                          seL4_Word unused2, seL4_Word unused3)
{
    (void)unused2;
    (void)unused3;
    adapter_server_private_counter = 0;
    const protected_rpc_region_binding_t region = {
        .region = {.opaque = ADAPTER_REGION_TOKEN},
        .local_base = (void *)shared_base,
        .size = BIT(seL4_PageBits),
        .access = PROTECTED_RPC_ACCESS_READ | PROTECTED_RPC_ACCESS_WRITE,
    };
    const protected_rpc_server_config_t config = {
        .handler = buffer_service,
        .regions = &region,
        .region_count = 1,
        .max_requests = ADAPTER_TOTAL_SERVER_CALLS,
    };
    return protected_rpc_serve(
        (protected_rpc_endpoint_t){.opaque = endpoint}, &config);
}

static void destroy_rpc_server(env_t env, sel4utils_process_t *server,
                               void *shadow_stack, void *caller_shared,
                               void *caller_mailbox,
                               vka_object_t *control_endpoint)
{
    if (shadow_stack != NULL) {
        vspace_unmap_pages(&server->vspace, shadow_stack, 1,
                           seL4_PageBits, VSPACE_FREE);
    }
    seL4_TCB_Suspend(server->thread.tcb.cptr);
    /* The process borrows the test's fault endpoint; it does not own it. */
    server->fault_endpoint.cptr = 0;
    sel4utils_destroy_process(server, &env->vka);
    if (caller_shared != NULL) {
        vspace_unmap_pages(&env->vspace, caller_shared, 1,
                           seL4_PageBits, VSPACE_FREE);
    }
    if (caller_mailbox != NULL) {
        vspace_unmap_pages(&env->vspace, caller_mailbox, 1,
                           seL4_PageBits, VSPACE_FREE);
    }
    vka_free_object(&env->vka, control_endpoint);
}

#ifdef CONFIG_PLAT_BLACKPARROT
#ifndef SEL4_RPC_FAULT_INJECTION
/* Compare both hardware-thread entry policies in this same caller/server
 * image. Every BIND starts clean, the first complete operation is retained,
 * and ABBA order exposes drift rather than attributing it to the mechanism.
 * Binding/process lifecycle is outside these operation intervals. */
static int test_thread_resume_operations(
    protected_rpc_endpoint_t endpoint,
    const protected_rpc_blackparrot_binding_t *fixed_binding,
    seL4_Word thread_entry, const protected_rpc_message_t *request)
{
    const unsigned modes[] = {0, 1, 1, 0};
    const protected_rpc_call_options_t options = {
        .route = PROTECTED_RPC_ROUTE_HARDWARE,
    };
    for (unsigned slot = 0; slot < 4; slot++) {
        protected_rpc_blackparrot_binding_t binding = *fixed_binding;
        if (modes[slot]) {
            binding.server_entry = thread_entry;
            binding.flags = PROTECTED_RPC_BLACKPARROT_BIND_THREAD_RESUME;
        }
        protected_rpc_status_t status =
            protected_rpc_blackparrot_bind(endpoint, &binding);
        test_eq(status, PROTECTED_RPC_OK);
        if (status != PROTECTED_RPC_OK) {
            return -1;
        }
        uint64_t total[ADAPTER_DISTRIBUTION_CALLS + 1];
        uint64_t pre[ADAPTER_DISTRIBUTION_CALLS + 1];
        uint64_t service[ADAPTER_DISTRIBUTION_CALLS + 1];
        uint64_t post[ADAPTER_DISTRIBUTION_CALLS + 1];
        uint64_t all_cycles = 0;
        for (size_t sample = 0; sample <= ADAPTER_DISTRIBUTION_CALLS; sample++) {
            protected_rpc_call_result_t result;
            const uint64_t start = read_cycles();
            status = protected_rpc_call(endpoint, request, &options, &result);
            const uint64_t end = read_cycles();
            total[sample] = end - start;
            test_eq(status, PROTECTED_RPC_OK);
            test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
            test_eq(result.reply.length, 4);
            test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
            test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
            const int components_valid = record_cycle_components(
                start, end, &result.reply, &pre[sample], &service[sample],
                &post[sample]);
            test_assert(components_valid);
            if (status != PROTECTED_RPC_OK
                || result.path != PROTECTED_RPC_PATH_HARDWARE
                || result.reply.length != 4
                || result.reply.words[0] != ADAPTER_SEARCH_BYTES - 1
                || result.reply.words[1] != ADAPTER_SEARCH_BYTES
                || !components_valid) {
                (void)protected_rpc_blackparrot_unbind(endpoint);
                return -1;
            }
            all_cycles += total[sample];
        }
        status = protected_rpc_blackparrot_unbind(endpoint);
        test_eq(status, PROTECTED_RPC_OK);
        if (status != PROTECTED_RPC_OK) {
            return -1;
        }
        printf("SEL4_RPC_THREAD_RAW slot=%u mode=%s calls=%u total_cycles=%" PRIu64
               " samples=", slot, modes[slot] ? "resume" : "fixed",
               (unsigned)ADAPTER_DISTRIBUTION_CALLS + 1, all_cycles);
        for (size_t sample = 0; sample <= ADAPTER_DISTRIBUTION_CALLS; sample++) {
            printf("%s%" PRIu64 ":%" PRIu64 ":%" PRIu64 ":%" PRIu64,
                   sample ? "," : "", total[sample], pre[sample],
                   service[sample], post[sample]);
        }
        printf("\n");
    }
    printf("SEL4_RPC_THREAD_RESUME modes=fixed,resume,resume,fixed "
           "work=same-handler route=hardware first=retained "
           "lifecycle=excluded\n");
    return 0;
}
#endif

#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
static int joined_sibling_calls(seL4_Word trigger, seL4_Word cap,
                                seL4_Word count, seL4_Word unused)
{
    (void)unused;
    const protected_rpc_endpoint_t ep = {.opaque = cap};
    (void)seL4_Recv(trigger, NULL);
    if (protected_rpc_blackparrot_join(ep) != PROTECTED_RPC_OK) return 1;
    for (unsigned i = 0; i < count; i++) {
        protected_rpc_message_t msg = {.length = 1, .words = {41}};
        protected_rpc_word_result_t r = protected_rpc_call_words(ep, &msg);
        if (r.disposition != PROTECTED_RPC_ATTEMPT_COMPLETED ||
            r.status != PROTECTED_RPC_OK || msg.length != 1 || msg.words[0] != 42) return 2;
        seL4_Yield();
    }
    return protected_rpc_blackparrot_unbind(ep) == PROTECTED_RPC_OK ? 0 : 3;
}
#endif

/* Deliberately bypass the caller runtime: a same-VSpace TCB must not gain
 * authority from either the token or the shared SATP. A zero-word request is
 * admissible to the transport; unauthorized entry would return COMPLETED
 * with the dispatcher's invalid-request status, rather than REVOKED. */
static int scheduling_sibling_probe(seL4_Word trigger, seL4_Word unused1,
                                     seL4_Word unused2, seL4_Word unused3)
{
    (void)unused1;
    (void)unused2;
    (void)unused3;
    (void)seL4_Recv((seL4_CPtr)trigger, NULL);
    const seL4_Word token = seL4_GetMR(0);
    register seL4_Word a0 __asm__("a0") = 0;
    register seL4_Word a1 __asm__("a1") = 0;
    register seL4_Word a2 __asm__("a2") = 0;
    register seL4_Word a3 __asm__("a3") = 0;
    register seL4_Word a4 __asm__("a4") = token;
    register seL4_Word a5 __asm__("a5") = 0;
    __asm__ volatile("csrrw a4, 0x808, a4"
                     : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3),
                       "+r"(a4), "+r"(a5)
                     : : "memory");
    seL4_SetMR(0, a4);
    seL4_Reply(seL4_MessageInfo_new(0, 0, 0, 1));
    return 0;
}

#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
#define ADAPTER_MULTI_CLIENT_CALLS 32u
#define ADAPTER_SECOND_CLIENT_BADGE 777u
#endif

#ifdef SEL4_RPC_OPERAND_ORDER_PROBE
/* Both paths reach the same call instruction. First settle a zero request
 * length, then change only how far the correct length is from the call.
 * A one-word request must yield one incremented reply word. */
__attribute__((noinline))
static int operand_order_call(uint64_t token, unsigned immediate, uint64_t value)
{
    register uint64_t a0 __asm__("a0") = value;
    register uint64_t a1 __asm__("a1") = 0;
    register uint64_t a2 __asm__("a2") = 0;
    register uint64_t a3 __asm__("a3") = 0;
    register uint64_t a4 __asm__("a4") = token;
    register uint64_t a5 __asm__("a5");
    register uint64_t length __asm__("t0") = bp_rpc_request_meta(1);
    __asm__ volatile(
        "li a5, 0\n"
        ".rept 8\n nop\n .endr\n"
        "bnez %[immediate], 1f\n"
        "mv a5, %[length]\n"
        ".rept 7\n nop\n .endr\n"
        "j 2f\n"
        "1: .rept 8\n nop\n .endr\n"
        "mv a5, %[length]\n"
        "2: csrrw a4, 0x808, a4"
        : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a4), "=&r"(a5)
        : [immediate] "r"((uint64_t)immediate), [length] "r"(length)
        : "memory");
    return a4 == BP_RPC_OUTCOME_COMPLETED
        && a5 == bp_rpc_reply_meta(1, PROTECTED_RPC_OK) && a0 == value + 1;
}
#endif

/* Multi-get application backends (see sel4_rpc_kvapp_run). */
static uint64_t kvapp_samples[SEL4_RPC_KVAPP_MEASURED];
static uint64_t kvapp_direct_checksum;

static uint64_t kvapp_clock(void)
{
    return read_cycles();
}

static protected_rpc_message_t kvapp_request(uint64_t key)
{
    protected_rpc_message_t request = {0};
    request.length = 2;
    request.words[0] = SEL4_RPC_OP_BTREE_GET;
    request.words[1] = key;
    return request;
}

static int kvapp_direct(void *ctx, uint64_t key, uint64_t *value)
{
    protected_rpc_message_t request = kvapp_request(key);
    protected_rpc_message_t reply = {0};
    if (sel4_rpc_bounded_search_service(ctx, &request, &reply, NULL)
        != PROTECTED_RPC_OK) {
        return 0;
    }
    *value = reply.words[1];
    return 1;
}

typedef struct {
    protected_rpc_endpoint_t endpoint;
    const protected_rpc_call_options_t *options;
} kvapp_call_ctx_t;

static int kvapp_generic(void *ctx, uint64_t key, uint64_t *value)
{
    const kvapp_call_ctx_t *call = ctx;
    protected_rpc_message_t request = kvapp_request(key);
    protected_rpc_call_result_t result;
    if (protected_rpc_call(call->endpoint, &request, call->options, &result)
        != PROTECTED_RPC_OK) {
        return 0;
    }
    *value = result.reply.words[1];
    return 1;
}

#ifdef CONFIG_PLAT_BLACKPARROT
static int kvapp_checked(void *ctx, uint64_t key, uint64_t *value)
{
    const protected_rpc_endpoint_t *endpoint = ctx;
    protected_rpc_message_t message = kvapp_request(key);
    const protected_rpc_word_result_t call =
        protected_rpc_call_words(*endpoint, &message);
    if (call.disposition != PROTECTED_RPC_ATTEMPT_COMPLETED
        || call.status != PROTECTED_RPC_OK || message.length < 2) {
        return 0;
    }
    *value = message.words[1];
    return 1;
}

typedef struct {
    protected_rpc_endpoint_t endpoint;
    const protected_rpc_blackparrot_binding_t *binding;
    unsigned interval, request, rebinds;
} kvapp_lease_t;

static int kvapp_lease_lookup(void *ctx, unsigned count, const uint64_t *keys,
                              uint64_t *values)
{
    kvapp_lease_t *lease = ctx;
    unsigned request = lease->request++;
    if (request >= SEL4_RPC_KVAPP_WARMUP && lease->interval &&
        (request - SEL4_RPC_KVAPP_WARMUP) % lease->interval == 0) {
        if (protected_rpc_blackparrot_unbind(lease->endpoint) != PROTECTED_RPC_OK ||
            protected_rpc_blackparrot_bind(lease->endpoint, lease->binding) != PROTECTED_RPC_OK) {
            return 0;
        }
        lease->rebinds++;
    }
    for (unsigned i = 0; i < count; i++) {
        if (!kvapp_checked(&lease->endpoint, keys[i], &values[i])) return 0;
    }
    return 1;
}

static int kvapp_lease_sweep(protected_rpc_endpoint_t endpoint,
                             const protected_rpc_blackparrot_binding_t *binding)
{
    static const unsigned intervals[] = {0, 64, 32, 16, 8, 4, 1};
    const unsigned cases = sizeof(intervals) / sizeof(intervals[0]);
    for (unsigned pass = 0; pass < 2; pass++) {
        for (unsigned i = 0; i < cases; i++) {
            unsigned interval = intervals[pass ? cases - 1 - i : i];
            kvapp_lease_t lease = {.endpoint = endpoint, .binding = binding, .interval = interval};
            sel4_rpc_kvapp_result_t result;
            sel4_rpc_kvapp_run(NULL, kvapp_lease_lookup, &lease, kvapp_clock, kvapp_samples, &result);
            unsigned expected = interval ? SEL4_RPC_KVAPP_MEASURED / interval : 0;
            if (result.failures || result.checksum != kvapp_direct_checksum ||
                result.lookups != SEL4_RPC_KVAPP_LOOKUPS || lease.request != SEL4_RPC_KVAPP_REQUESTS ||
                lease.rebinds != expected) return 0;
            printf("SEL4_RPC_KV_LEASE pass=%u interval=%u rebinds=%u cycles=%" PRIu64
                   " checksum=0x%" PRIx64 "\n", pass, interval, lease.rebinds,
                   result.total_cycles, result.checksum);
        }
    }
    return 1;
}

#ifndef CONFIG_BLACKPARROT_RPC_RETARGET
static int kvapp_lean(void *ctx, uint64_t key, uint64_t *value)
{
    (void)ctx;
    uint64_t words[4] = {SEL4_RPC_OP_BTREE_GET, key, 0, 0};
    uint64_t reply_meta = 0;
    if (protected_rpc_blackparrot_call_fast(words, 2, &reply_meta)
            != BP_RPC_OUTCOME_COMPLETED
        || bp_rpc_reply_status(reply_meta) != PROTECTED_RPC_OK) {
        return 0;
    }
    *value = words[1];
    return 1;
}
#endif
#endif

typedef struct {
    protected_rpc_endpoint_t endpoint;
    unsigned max_keys;
} kvapp_batch_ctx_t;

static int kvapp_batch_ipc(void *ctx, unsigned count, const uint64_t *keys, uint64_t *values)
{
    const kvapp_batch_ctx_t *batch = ctx;
    for (unsigned start = 0; start < count; start += batch->max_keys) {
        unsigned n = count - start;
        if (n > batch->max_keys) n = batch->max_keys;
        for (unsigned i = 0; i < n; i++) seL4_SetMR(i, keys[start + i]);
        seL4_MessageInfo_t reply = seL4_Call(batch->endpoint.opaque, seL4_MessageInfo_new(0, 0, 0, n));
        if (seL4_MessageInfo_get_label(reply) || seL4_MessageInfo_get_length(reply) != n) return 0;
        for (unsigned i = 0; i < n; i++) values[start + i] = seL4_GetMR(i);
    }
    return 1;
}

/* Returns nonzero when the run completed and matched the direct oracle. */
static int kvapp_measure(const char *path, sel4_rpc_kvapp_lookup_t lookup,
                         void *ctx)
{
    sel4_rpc_kvapp_result_t result;
    sel4_rpc_kvapp_run(lookup, lookup ? NULL : kvapp_batch_ipc, ctx, kvapp_clock, kvapp_samples, &result);
    if (lookup == kvapp_direct) {
        kvapp_direct_checksum = result.checksum;
    }
    const int match = result.checksum == kvapp_direct_checksum;
    printf("SEL4_RPC_KVAPP path=%s requests=%u lookups=%" PRIu64
           " failures=%" PRIu64 " checksum=0x%" PRIx64 " match=%d"
           " measured_total_cycles=%" PRIu64 "\n",
           path, SEL4_RPC_KVAPP_MEASURED, result.lookups, result.failures,
           result.checksum, match, result.total_cycles);
    uint64_t size_cycles[SEL4_RPC_KVAPP_MAX_KEYS + 1] = {0};
    unsigned size_requests[SEL4_RPC_KVAPP_MAX_KEYS + 1] = {0};
    for (unsigned i = 0; i < SEL4_RPC_KVAPP_MEASURED; i++) {
        unsigned keys = sel4_rpc_kvapp_key_count(i + SEL4_RPC_KVAPP_WARMUP);
        size_cycles[keys] += kvapp_samples[i];
        size_requests[keys]++;
    }
    for (unsigned keys = 1; keys <= SEL4_RPC_KVAPP_MAX_KEYS; keys++) {
        printf("SEL4_RPC_KV_SIZE path=%s keys=%u requests=%u cycles=%" PRIu64 "\n",
               path, keys, size_requests[keys], size_cycles[keys]);
    }
    char name[48];
    snprintf(name, sizeof(name), "kvapp/%s", path);
    print_cycle_distribution(name, kvapp_samples, SEL4_RPC_KVAPP_MEASURED);
    return match && result.failures == 0
           && result.lookups == SEL4_RPC_KVAPP_LOOKUPS;
}

static void print_sweep(void)
{
#ifdef SEL4_RPC_IMMEDIATE_META_PROBE
    printf("SEL4_RPC_RAW_RETRIES total=%" PRIu64 "\n",
           __atomic_load_n(&protected_rpc_blackparrot_raw_retries, __ATOMIC_RELAXED));
#else
    printf("SEL4_RPC_SWEEP_SKIPPED path=hardware-raw-client reason=probe-disabled\n");
#endif
    for (unsigned workload = 0; workload < ADAPTER_SWEEP; workload++) {
        for (unsigned path = 0; path < SWEEP_PATHS; path++) {
#ifndef SEL4_RPC_IMMEDIATE_META_PROBE
            if (path == SWEEP_RAW) {
                continue;
            }
#endif
            char name[64];
            snprintf(name, sizeof(name), "sweep/%s/%s",
                     sweep_names[workload], sweep_path_names[path]);
            print_cycle_distribution(name, sweep_samples[path][workload],
                                     ADAPTER_NULL_CALLS);
            if (path >= SWEEP_RAW) {
                printf("SEL4_RPC_SWEEP_FAILURES path=%s workload=%s failed=%u\n",
                       sweep_path_names[path], sweep_names[workload],
                       sweep_failures[path][workload]);
            }
        }
    }
}

static int same_vspace_receiver(seL4_Word endpoint, seL4_Word unused1,
                                seL4_Word unused2, seL4_Word unused3)
{
    (void)unused1;
    (void)unused2;
    (void)unused3;
    seL4_Word badge = 0;
    (void)seL4_Recv((seL4_CPtr)endpoint, &badge);
    return 0;
}

static int test_blackparrot_rejects_same_vspace(env_t env)
{
    const seL4_CPtr endpoint = vka_alloc_endpoint_leaky(&env->vka);
    test_assert(endpoint != 0);

    helper_thread_t server;
    create_helper_thread(env, &server);
    set_helper_priority(env, &server, OUR_PRIO);
    start_helper(env, &server, (helper_fn_t)same_vspace_receiver,
                 endpoint, 0, 0, 0);
    /* Run the helper until it becomes the endpoint's sole receiver. */
    seL4_Yield();

    const protected_rpc_blackparrot_binding_t binding = {
        .server_tcb = get_helper_tcb(&server),
        .server_entry = (uintptr_t)same_vspace_receiver,
        .server_sp = get_helper_initial_stack_pointer(&server),
        .request_words = 4,
        .reply_words = 1,
    };
    test_eq(protected_rpc_blackparrot_bind(
                (protected_rpc_endpoint_t){.opaque = endpoint}, &binding),
            PROTECTED_RPC_DENIED);
    cleanup_helper(env, &server);
    return sel4test_get_result();
}

static int test_blackparrot_hardware_binding(env_t env)
{
#ifndef SEL4_RPC_FAULT_INJECTION
    test_eq(test_blackparrot_rejects_same_vspace(env), 0);
#endif

    sel4utils_process_t server = {0};
    cspacepath_t endpoint_path;
    seL4_CPtr endpoint = vka_alloc_endpoint_leaky(&env->vka);
    test_assert(endpoint != 0);

    vka_object_t control_endpoint = {0};
    test_eq(vka_alloc_endpoint(&env->vka, &control_endpoint), 0);
    if (control_endpoint.cptr == 0) {
        return sel4test_get_result();
    }

    sel4utils_process_config_t config = process_config_default_simple(
        &env->simple, ADAPTER_BP_SERVER_IMAGE, OUR_PRIO);
    config = process_config_asid_pool(config, env->asid_pool);
    config = process_config_create_cnode(config, 10);
    vka_object_t fault_endpoint = {.cptr = env->endpoint};
    config = process_config_fault_endpoint(config, fault_endpoint);
    int error = sel4utils_configure_process_custom(
        &server, &env->vka, &env->vspace, config);
    test_eq(error, 0);
    if (error != 0) {
        vka_free_object(&env->vka, &control_endpoint);
        return sel4test_get_result();
    }

    void *shadow_stack = vspace_new_pages(
        &server.vspace, seL4_AllRights, 1, seL4_PageBits);
    test_assert(shadow_stack != NULL);
    if (shadow_stack == NULL) {
        destroy_rpc_server(env, &server, NULL, NULL, NULL, &control_endpoint);
        return sel4test_get_result();
    }

    void *shared_base = vspace_new_pages(
        &env->vspace, seL4_AllRights, 1, seL4_PageBits);
    test_assert(shared_base != NULL);
    if (shared_base == NULL) {
        destroy_rpc_server(env, &server, shadow_stack, NULL, NULL,
                           &control_endpoint);
        return sel4test_get_result();
    }
    memset(shared_base, 'a', ADAPTER_SEARCH_BYTES);
    ((unsigned char *)shared_base)[ADAPTER_SEARCH_BYTES - 1] =
        (unsigned char)ADAPTER_SEARCH_NEEDLE;
    void *server_shared_base = vspace_share_mem(
        &env->vspace, &server.vspace, shared_base, 1, seL4_PageBits,
        seL4_CapRights_new(false, false, true, false), true);
    test_assert(server_shared_base != NULL);
    if (server_shared_base == NULL) {
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           NULL,
                           &control_endpoint);
        return sel4test_get_result();
    }

    void *mailbox_base = vspace_new_pages(
        &env->vspace, seL4_AllRights, 1, seL4_PageBits);
    test_assert(mailbox_base != NULL);
    if (mailbox_base == NULL) {
        destroy_rpc_server(env, &server, shadow_stack, shared_base, NULL,
                           &control_endpoint);
        return sel4test_get_result();
    }
    memset(mailbox_base, 0, BIT(seL4_PageBits));
    void *server_mailbox_base = vspace_share_mem(
        &env->vspace, &server.vspace, mailbox_base, 1, seL4_PageBits,
        seL4_CapRights_new(false, false, true, true), true);
    test_assert(server_mailbox_base != NULL);
    if (server_mailbox_base == NULL) {
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           mailbox_base, &control_endpoint);
        return sel4test_get_result();
    }

    const seL4_CPtr request_notification =
        vka_alloc_notification_leaky(&env->vka);
    const seL4_CPtr reply_notification =
        vka_alloc_notification_leaky(&env->vka);
    test_assert(request_notification != 0);
    test_assert(reply_notification != 0);
    if (request_notification == 0 || reply_notification == 0) {
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           mailbox_base, &control_endpoint);
        return sel4test_get_result();
    }

    vka_cspace_make_path(&env->vka, endpoint, &endpoint_path);
    const seL4_CPtr remote_endpoint =
        sel4utils_copy_path_to_process(&server, endpoint_path);
    test_assert(remote_endpoint != (seL4_CPtr)-1);
    cspacepath_t control_path;
    vka_cspace_make_path(&env->vka, control_endpoint.cptr, &control_path);
    const seL4_CPtr remote_control =
        sel4utils_copy_path_to_process(&server, control_path);
    cspacepath_t request_notification_path;
    vka_cspace_make_path(&env->vka, request_notification,
                         &request_notification_path);
    const seL4_CPtr remote_request_notification =
        sel4utils_copy_path_to_process(&server, request_notification_path);
    cspacepath_t reply_notification_path;
    vka_cspace_make_path(&env->vka, reply_notification,
                         &reply_notification_path);
    const seL4_CPtr remote_reply_notification =
        sel4utils_copy_path_to_process(&server, reply_notification_path);
    test_assert(remote_control != (seL4_CPtr)-1);
    test_assert(remote_request_notification != (seL4_CPtr)-1);
    test_assert(remote_reply_notification != (seL4_CPtr)-1);
    if (remote_endpoint == (seL4_CPtr)-1
        || remote_control == (seL4_CPtr)-1
        || remote_request_notification == (seL4_CPtr)-1
        || remote_reply_notification == (seL4_CPtr)-1) {
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           mailbox_base,
                           &control_endpoint);
        return sel4test_get_result();
    }

    char arg_strings[ADAPTER_BP_SERVER_ARGS][WORD_STRING_SIZE];
    char *args[ADAPTER_BP_SERVER_ARGS];
    sel4utils_create_word_args(arg_strings, args, ADAPTER_BP_SERVER_ARGS,
                               remote_endpoint, remote_control,
                               (seL4_Word)server_shared_base,
                               ADAPTER_REGION_TOKEN,
                               remote_request_notification,
                               remote_reply_notification,
                               (seL4_Word)server_mailbox_base);
    error = sel4utils_spawn_process_v(&server, &env->vka, &env->vspace,
                                      ADAPTER_BP_SERVER_ARGS, args, 1);
    test_eq(error, 0);
    if (error != 0) {
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           mailbox_base,
                           &control_endpoint);
        return sel4test_get_result();
    }

    seL4_Word badge = 0;
    seL4_MessageInfo_t ready = seL4_Recv(control_endpoint.cptr, &badge);
    test_eq(seL4_MessageInfo_get_label(ready), 0);
    test_eq(seL4_MessageInfo_get_length(ready), 9);
    const seL4_Word hardware_entry = seL4_GetMR(0);
    const seL4_Word hardware_gp = seL4_GetMR(1);
    const seL4_Word hardware_state = seL4_GetMR(2);
    const seL4_Word hardware_thread_entry = seL4_GetMR(3);
    const seL4_Word lean_entry = seL4_GetMR(4);
    const seL4_Word lean_state = seL4_GetMR(5);
    const seL4_Word word_state = seL4_GetMR(6);
    const seL4_Word library_entry = seL4_GetMR(7);
    const seL4_Word library_state = seL4_GetMR(8);
    test_assert(lean_entry != 0 && lean_state != 0 && word_state != 0);
    test_assert(hardware_entry != 0);
    test_assert(hardware_gp != 0);
    test_assert(hardware_state != 0);
    test_assert(hardware_thread_entry != 0);
    /* The server first waits on the request notification. After the matched
     * notification calls below it enters the ordinary endpoint receive loop. */

    cspacepath_t caller_endpoint_path;
    error = vka_cspace_alloc_path(&env->vka, &caller_endpoint_path);
    test_eq(error, 0);
    if (error == 0) {
        error = vka_cnode_mint(&caller_endpoint_path, &endpoint_path,
                               seL4_AllRights,
                               SEL4_RPC_SEARCH_CALLER_BADGE);
        test_eq(error, 0);
    }
    if (error != 0) {
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           mailbox_base, &control_endpoint);
        return sel4test_get_result();
    }
    const protected_rpc_endpoint_t rpc_endpoint = {
        .opaque = caller_endpoint_path.capPtr,
    };
    protected_rpc_message_t request = {0};
    const protected_rpc_buffer_ref_t search_ref = {
        .region = {.opaque = ADAPTER_REGION_TOKEN},
        .offset = 0,
        .length = ADAPTER_SEARCH_BYTES,
    };
    test_assert(protected_rpc_encode_buffer(&request, 0, search_ref));
    request.words[3] = ADAPTER_SEARCH_NEEDLE;
    request.length = 4;
    protected_rpc_call_result_t result;

    const protected_rpc_region_binding_t local_region = {
        .region = {.opaque = ADAPTER_REGION_TOKEN},
        .local_base = shared_base,
        .size = BIT(seL4_PageBits),
        .access = PROTECTED_RPC_ACCESS_READ,
    };
    const protected_rpc_server_config_t local_config = {
        .handler = sel4_rpc_bounded_search_service,
        .regions = &local_region,
        .region_count = 1,
    };
    const protected_rpc_call_context_t local_context = {
        .server_config = &local_config,
    };
    protected_rpc_message_t local_reply = {0};
    uint64_t direct_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t hardware_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t software_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t notification_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t direct_pre_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t direct_service_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t direct_post_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t hardware_pre_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t hardware_service_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t hardware_post_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t software_pre_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t software_service_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t software_post_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t notification_pre_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t notification_service_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t notification_post_samples[ADAPTER_DISTRIBUTION_CALLS];
    uint64_t direct_l1d_cold_samples[ADAPTER_L1D_COLD_CALLS];
    uint64_t hardware_l1d_cold_samples[ADAPTER_L1D_COLD_CALLS];
    uint64_t software_l1d_cold_samples[ADAPTER_L1D_COLD_CALLS];
    uint64_t notification_l1d_cold_samples[ADAPTER_L1D_COLD_CALLS];
    uint64_t direct_hierarchy_cold_samples[ADAPTER_HIERARCHY_COLD_CALLS];
    uint64_t hardware_hierarchy_cold_samples[ADAPTER_HIERARCHY_COLD_CALLS];
    uint64_t software_hierarchy_cold_samples[ADAPTER_HIERARCHY_COLD_CALLS];
    uint64_t notification_hierarchy_cold_samples[
        ADAPTER_HIERARCHY_COLD_CALLS];
    uint64_t direct_elapsed = 0;
    uint64_t notification_elapsed = 0;
    uint64_t software_elapsed = 0;
#ifndef SEL4_RPC_FAULT_INJECTION
    uint64_t direct_start = 0;
    for (seL4_Word call = 0;
         call < ADAPTER_WARMUP_CALLS + ADAPTER_MEASURED_CALLS; call++) {
        if (call == ADAPTER_WARMUP_CALLS) {
            direct_start = read_cycles();
        }
        test_eq(sel4_rpc_bounded_search_service(
                    &local_context, &request, &local_reply, NULL),
                PROTECTED_RPC_OK);
        test_eq(local_reply.length, 4);
        test_eq(local_reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(local_reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    direct_elapsed = read_cycles() - direct_start;
    for (size_t sample = 0; sample < ADAPTER_DISTRIBUTION_CALLS; sample++) {
        const uint64_t sample_start = read_cycles();
        protected_rpc_status_t status = sel4_rpc_bounded_search_service(
            &local_context, &request, &local_reply, NULL);
        const uint64_t sample_end = read_cycles();
        direct_samples[sample] = sample_end - sample_start;
        test_assert(record_cycle_components(
            sample_start, sample_end, &local_reply,
            &direct_pre_samples[sample], &direct_service_samples[sample],
            &direct_post_samples[sample]));
        test_eq(status, PROTECTED_RPC_OK);
        test_eq(local_reply.length, 4);
        test_eq(local_reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(local_reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    for (size_t sample = 0; sample < ADAPTER_L1D_COLD_CALLS; sample++) {
        flush_l1_data_cache();
        const uint64_t sample_start = read_cycles();
        protected_rpc_status_t status = sel4_rpc_bounded_search_service(
            &local_context, &request, &local_reply, NULL);
        direct_l1d_cold_samples[sample] = read_cycles() - sample_start;
        test_eq(status, PROTECTED_RPC_OK);
        test_eq(local_reply.length, 4);
        test_eq(local_reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(local_reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    for (size_t sample = 0; sample < ADAPTER_HIERARCHY_COLD_CALLS; sample++) {
        evict_data_cache_hierarchy();
        const uint64_t sample_start = read_cycles();
        protected_rpc_status_t status = sel4_rpc_bounded_search_service(
            &local_context, &request, &local_reply, NULL);
        direct_hierarchy_cold_samples[sample] = read_cycles() - sample_start;
        test_eq(status, PROTECTED_RPC_OK);
        test_eq(local_reply.length, 4);
        test_eq(local_reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(local_reply.words[1], ADAPTER_SEARCH_BYTES);
    }

    {
        for (unsigned workload = 0; workload < ADAPTER_SWEEP; workload++) {
            for (size_t sample = 0;
                 sample < ADAPTER_WARMUP_CALLS + ADAPTER_NULL_CALLS; sample++) {
                protected_rpc_message_t sweep_req = sweep_request(workload, sample);
                protected_rpc_message_t sweep_reply = {0};
                const uint64_t expect = sweep_expect(&sweep_req);
                const uint64_t sample_start = read_cycles();
                protected_rpc_status_t status = sel4_rpc_bounded_search_service(
                    &local_context, &sweep_req, &sweep_reply, NULL);
                const uint64_t sample_end = read_cycles();
                if (sample >= ADAPTER_WARMUP_CALLS) {
                    sweep_samples[SWEEP_DIRECT][workload]
                        [sample - ADAPTER_WARMUP_CALLS] = sample_end - sample_start;
                }
                test_eq(status, PROTECTED_RPC_OK);
                test_eq(sweep_reply.words[sweep_reply_index(&sweep_req)], expect);
            }
        }
    }
    test_assert(kvapp_measure("in-process", kvapp_direct, (void *)&local_context));

    volatile sel4_rpc_notification_mailbox_t *notification_mailbox =
        mailbox_base;
    protected_rpc_message_t notification_reply = {0};
    uint64_t notification_sequence = 0;
    uint64_t notification_start = 0;
    for (seL4_Word call = 0;
         call < ADAPTER_WARMUP_CALLS + ADAPTER_NOTIFICATION_CALLS; call++) {
        if (call == ADAPTER_WARMUP_CALLS) {
            notification_start = read_cycles();
        }
        notification_sequence++;
        test_eq(notification_call(
                    request_notification, reply_notification,
                    notification_mailbox, notification_sequence, &request,
                    &notification_reply),
                PROTECTED_RPC_OK);
        test_eq(notification_reply.length, 4);
        test_eq(notification_reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(notification_reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    notification_elapsed = read_cycles() - notification_start;
    for (size_t sample = 0; sample < ADAPTER_DISTRIBUTION_CALLS; sample++) {
        notification_sequence++;
        const uint64_t sample_start = read_cycles();
        protected_rpc_status_t status = notification_call(
            request_notification, reply_notification, notification_mailbox,
            notification_sequence, &request, &notification_reply);
        const uint64_t sample_end = read_cycles();
        notification_samples[sample] = sample_end - sample_start;
        test_assert(record_cycle_components(
            sample_start, sample_end, &notification_reply,
            &notification_pre_samples[sample],
            &notification_service_samples[sample],
            &notification_post_samples[sample]));
        test_eq(status, PROTECTED_RPC_OK);
        test_eq(notification_reply.length, 4);
        test_eq(notification_reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(notification_reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    for (size_t sample = 0; sample < ADAPTER_L1D_COLD_CALLS; sample++) {
        flush_l1_data_cache();
        notification_sequence++;
        const uint64_t sample_start = read_cycles();
        protected_rpc_status_t status = notification_call(
            request_notification, reply_notification, notification_mailbox,
            notification_sequence, &request, &notification_reply);
        notification_l1d_cold_samples[sample] =
            read_cycles() - sample_start;
        test_eq(status, PROTECTED_RPC_OK);
        test_eq(notification_reply.length, 4);
        test_eq(notification_reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(notification_reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    for (size_t sample = 0; sample < ADAPTER_HIERARCHY_COLD_CALLS; sample++) {
        evict_data_cache_hierarchy();
        notification_sequence++;
        const uint64_t sample_start = read_cycles();
        protected_rpc_status_t status = notification_call(
            request_notification, reply_notification, notification_mailbox,
            notification_sequence, &request, &notification_reply);
        notification_hierarchy_cold_samples[sample] =
            read_cycles() - sample_start;
        test_eq(status, PROTECTED_RPC_OK);
        test_eq(notification_reply.length, 4);
        test_eq(notification_reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(notification_reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    test_eq(notification_sequence, SEL4_RPC_SEARCH_NOTIFICATION_REQUESTS);
    /* Let the server leave its notification loop and block on the endpoint. */
    seL4_Yield();

    kvapp_batch_ctx_t batch = {.endpoint = rpc_endpoint};
    static const char *const batch_names[] = {"batched-ipc", "chunk4-ipc-a", "chunk4-ipc-b", "batched-ipc-b"};
    for (unsigned pass = 0; pass < SEL4_RPC_KVAPP_BATCH_PASSES; pass++) {
        batch.max_keys = sel4_rpc_kvapp_batch_limit(pass);
        test_assert(kvapp_measure(batch_names[pass], NULL, &batch));
    }
    const protected_rpc_call_options_t software = {
        .route = PROTECTED_RPC_ROUTE_SOFTWARE,
    };
    uint64_t software_start = 0;
    for (seL4_Word call = 0;
         call < ADAPTER_WARMUP_CALLS + ADAPTER_BP_SOFTWARE_CALLS; call++) {
        if (call == ADAPTER_WARMUP_CALLS) {
            software_start = read_cycles();
        }
        test_eq(protected_rpc_call(rpc_endpoint, &request, &software, &result),
                PROTECTED_RPC_OK);
        test_eq(result.path, PROTECTED_RPC_PATH_SOFTWARE);
        test_eq(result.reply.length, 4);
        test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    software_elapsed = read_cycles() - software_start;
    for (size_t sample = 0; sample < ADAPTER_DISTRIBUTION_CALLS; sample++) {
        const uint64_t sample_start = read_cycles();
        protected_rpc_status_t status = protected_rpc_call(
            rpc_endpoint, &request, &software, &result);
        const uint64_t sample_end = read_cycles();
        software_samples[sample] = sample_end - sample_start;
        test_assert(record_cycle_components(
            sample_start, sample_end, &result.reply,
            &software_pre_samples[sample], &software_service_samples[sample],
            &software_post_samples[sample]));
        test_eq(status, PROTECTED_RPC_OK);
        test_eq(result.path, PROTECTED_RPC_PATH_SOFTWARE);
        test_eq(result.reply.length, 4);
        test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    {
        for (unsigned workload = 0; workload < ADAPTER_SWEEP; workload++) {
            for (size_t sample = 0;
                 sample < ADAPTER_WARMUP_CALLS + ADAPTER_NULL_CALLS; sample++) {
                protected_rpc_message_t sweep_req = sweep_request(workload, sample);
                const uint64_t expect = sweep_expect(&sweep_req);
                const uint64_t sample_start = read_cycles();
                protected_rpc_status_t status = protected_rpc_call(
                    rpc_endpoint, &sweep_req, &software, &result);
                const uint64_t sample_end = read_cycles();
                if (sample >= ADAPTER_WARMUP_CALLS) {
                    sweep_samples[SWEEP_SOFTWARE][workload]
                        [sample - ADAPTER_WARMUP_CALLS] = sample_end - sample_start;
                }
                test_eq(status, PROTECTED_RPC_OK);
                test_eq(result.path, PROTECTED_RPC_PATH_SOFTWARE);
                test_eq(result.reply.words[sweep_reply_index(&sweep_req)], expect);
            }
        }
    }
    {
        kvapp_call_ctx_t kvapp_software = {.endpoint = rpc_endpoint,
                                           .options = &software};
        test_assert(kvapp_measure("software", kvapp_generic, &kvapp_software));
    }
    for (size_t sample = 0; sample < ADAPTER_L1D_COLD_CALLS; sample++) {
        flush_l1_data_cache();
        const uint64_t sample_start = read_cycles();
        protected_rpc_status_t status = protected_rpc_call(
            rpc_endpoint, &request, &software, &result);
        software_l1d_cold_samples[sample] = read_cycles() - sample_start;
        test_eq(status, PROTECTED_RPC_OK);
        test_eq(result.path, PROTECTED_RPC_PATH_SOFTWARE);
        test_eq(result.reply.length, 4);
        test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    for (size_t sample = 0; sample < ADAPTER_HIERARCHY_COLD_CALLS; sample++) {
        evict_data_cache_hierarchy();
        const uint64_t sample_start = read_cycles();
        protected_rpc_status_t status = protected_rpc_call(
            rpc_endpoint, &request, &software, &result);
        software_hierarchy_cold_samples[sample] = read_cycles() - sample_start;
        test_eq(status, PROTECTED_RPC_OK);
        test_eq(result.path, PROTECTED_RPC_PATH_SOFTWARE);
        test_eq(result.reply.length, 4);
        test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    }
#else
    /* The fault-only server skips notification and software baselines and
     * proceeds directly from its ready message to endpoint receive. */
    seL4_Yield();
#endif

    const protected_rpc_blackparrot_binding_t binding = {
        .server_tcb = server.thread.tcb.cptr,
        .server_entry = hardware_entry,
        .server_sp = (uintptr_t)shadow_stack + BIT(seL4_PageBits),
        .server_gp = hardware_gp,
        .server_tp = hardware_state,
        .request_words = 4,
        .reply_words = 4,
        .region = {
            .region = {.opaque = ADAPTER_REGION_TOKEN},
            .caller_base = (uintptr_t)shared_base,
            .server_base = (uintptr_t)server_shared_base,
            .size = BIT(seL4_PageBits),
            .access = PROTECTED_RPC_ACCESS_READ,
        },
    };

    /* The region name alone grants nothing. The kernel must reject both a
     * different physical page and a permission wider than the server map. */
    protected_rpc_blackparrot_binding_t invalid_binding = binding;
    invalid_binding.region.server_base = (uintptr_t)shadow_stack;
    test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &invalid_binding),
            PROTECTED_RPC_DENIED);
    invalid_binding = binding;
    invalid_binding.region.access = PROTECTED_RPC_ACCESS_READ
                                    | PROTECTED_RPC_ACCESS_WRITE;
    test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &invalid_binding),
            PROTECTED_RPC_DENIED);
    invalid_binding = binding;
    invalid_binding.server_tp = BIT(37);
    test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &invalid_binding),
            PROTECTED_RPC_DENIED);
    printf("SEL4_RPC_REGION_GUARD physical-mismatch=denied "
           "write-escalation=denied runtime-state=denied\n");

    /* Allocate and park all probe objects before BIND. Creating helper stacks
     * or mappings while bound would revoke independently of scheduling. */
    vka_object_t scheduling_trigger = {0};
    error = vka_alloc_endpoint(&env->vka, &scheduling_trigger);
    test_eq(error, 0);
    if (error != 0) {
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           mailbox_base, &control_endpoint);
        return sel4test_get_result();
    }
#ifndef SEL4_RPC_FAULT_INJECTION
    cspacepath_t deletion_probe_path;
    error = vka_cspace_alloc_path(&env->vka, &deletion_probe_path);
    test_eq(error, 0);
    if (error != 0) {
        vka_free_object(&env->vka, &scheduling_trigger);
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           mailbox_base, &control_endpoint);
        return sel4test_get_result();
    }
    error = vka_cnode_copy(&deletion_probe_path, &caller_endpoint_path,
                           seL4_AllRights);
    test_eq(error, 0);
    if (error != 0) {
        vka_cspace_free_path(&env->vka, deletion_probe_path);
        vka_free_object(&env->vka, &scheduling_trigger);
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           mailbox_base, &control_endpoint);
        return sel4test_get_result();
    }
    cspacepath_t moved_probe_path;
    error = vka_cspace_alloc_path(&env->vka, &moved_probe_path);
    test_eq(error, 0);
    if (error != 0) {
        test_eq(vka_cnode_delete(&deletion_probe_path), 0);
        vka_cspace_free_path(&env->vka, deletion_probe_path);
        vka_free_object(&env->vka, &scheduling_trigger);
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           mailbox_base, &control_endpoint);
        return sel4test_get_result();
    }
#endif
    helper_thread_t scheduling_sibling;
    create_helper_thread(env, &scheduling_sibling);
    set_helper_priority(env, &scheduling_sibling, OUR_PRIO);
    start_helper(env, &scheduling_sibling, (helper_fn_t)scheduling_sibling_probe,
                 scheduling_trigger.cptr, 0, 0, 0);
    seL4_Yield(); /* sibling is now blocked on its separate trigger endpoint */

    protected_rpc_status_t bind_status = protected_rpc_blackparrot_bind(
        rpc_endpoint, &binding);
    /* Save the kernel result before diagnostics or another syscall can use
     * the IPC buffer. Only this adversarial test exports the private token. */
    const seL4_Word scheduling_token = seL4_GetMR(0);
    test_eq(bind_status, PROTECTED_RPC_OK);
    if (bind_status != PROTECTED_RPC_OK) {
        /* A rejected bind cannot produce meaningful forced-hardware results. */
        cleanup_helper(env, &scheduling_sibling);
#ifndef SEL4_RPC_FAULT_INJECTION
        test_eq(vka_cnode_delete(&deletion_probe_path), 0);
        vka_cspace_free_path(&env->vka, deletion_probe_path);
        vka_cspace_free_path(&env->vka, moved_probe_path);
#endif
        vka_free_object(&env->vka, &scheduling_trigger);
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           mailbox_base,
                           &control_endpoint);
        return sel4test_get_result();
    }
    printf("SEL4_RPC_BIND accepted\n");
#ifdef SEL4_RPC_OPERAND_ORDER_PROBE
    for (unsigned immediate = 0; immediate < 2; immediate++) {
        printf("SEL4_RPC_OPERAND_ORDER gap=%u begin\n", immediate ? 0u : 8u);
        unsigned passed = 0;
        for (unsigned i = 0; i < 16; i++) {
            passed += operand_order_call(scheduling_token, immediate, 41 + i);
        }
        printf("SEL4_RPC_OPERAND_ORDER gap=%u calls=16 verified=%u\n",
               immediate ? 0u : 8u, passed);
        test_eq(passed, 16u);
    }
#endif

    const protected_rpc_call_options_t hardware = {
        .route = PROTECTED_RPC_ROUTE_HARDWARE,
    };
#ifdef SEL4_RPC_FAULT_INJECTION
    /* A synchronous server fault is a committed failure: the caller resumes
     * once and retry cannot enter the quarantined generation. Switching to
     * the sibling must make the kernel consume the authenticated fault record
     * and revoke before another TCB can run. The runtime must recover even
     * though its later UNBIND therefore has no kernel slot left to reap. */
    protected_rpc_message_t fault_request = request;
    fault_request.words[3] = SEL4_RPC_FAULT_NEEDLE;
    test_eq(protected_rpc_call(
                rpc_endpoint, &fault_request, &hardware, &result),
            PROTECTED_RPC_SERVER_FAULT);
    test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
    test_eq(result.reply.length, 0);
    test_eq(protected_rpc_call(
                rpc_endpoint, &fault_request, &hardware, &result),
            PROTECTED_RPC_REVOKED);
    test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
    test_eq(result.reply.length, 0);
    seL4_SetMR(0, scheduling_token);
    seL4_MessageInfo_t fault_probe_reply = seL4_Call(
        scheduling_trigger.cptr, seL4_MessageInfo_new(0, 0, 0, 1));
    test_eq(seL4_MessageInfo_get_label(fault_probe_reply), 0);
    test_eq(seL4_MessageInfo_get_length(fault_probe_reply), 1);
    test_eq(seL4_GetMR(0), BP_RPC_OUTCOME_REVOKED);
    /* Check before helper teardown: unmapping its stack could independently
     * revoke the faulted slot and conceal a missing scheduler-exit hook. */
    test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint),
            PROTECTED_RPC_DENIED);
    test_eq(wait_for_helper(&scheduling_sibling), 0);
    cleanup_helper(env, &scheduling_sibling);
    vka_free_object(&env->vka, &scheduling_trigger);
    test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint),
            PROTECTED_RPC_DENIED);
    test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &binding),
            PROTECTED_RPC_OK);
    test_eq(protected_rpc_call(rpc_endpoint, &request, &hardware, &result),
            PROTECTED_RPC_OK);
    test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
    test_eq(result.reply.length, 4);
    test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
    test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    printf("SEL4_RPC_FAULT_SCHEDULING sibling=denied cleanup=verified "
           "rebind=verified\n");

    /* The privileged snapshot's PC may itself be outside the range admitted
     * for initial user entry. It must still be consumable during teardown. */
    fault_request.words[3] = SEL4_RPC_FAULT_OUTSIDE_USER_NEEDLE;
    test_eq(protected_rpc_call(
                rpc_endpoint, &fault_request, &hardware, &result),
            PROTECTED_RPC_SERVER_FAULT);
    test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
    test_eq(result.reply.length, 0);
    test_eq(protected_rpc_call(
                rpc_endpoint, &fault_request, &hardware, &result),
            PROTECTED_RPC_REVOKED);
    test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
    test_eq(result.reply.length, 0);
    test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint), PROTECTED_RPC_OK);
    test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &binding),
            PROTECTED_RPC_OK);
    test_eq(protected_rpc_call(rpc_endpoint, &request, &hardware, &result),
            PROTECTED_RPC_OK);
    test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
    test_eq(result.reply.length, 4);
    test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
    test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint), PROTECTED_RPC_OK);
    printf("SEL4_RPC_FAULT_PC outside-user=verified cleanup=verified "
           "rebind=verified\n");
    /* The thread mode must deliver the same terminal outcome after it has
     * already suspended once, then start clean after explicit replacement. */
    protected_rpc_blackparrot_binding_t thread_binding = binding;
    thread_binding.server_entry = hardware_thread_entry;
    thread_binding.flags = PROTECTED_RPC_BLACKPARROT_BIND_THREAD_RESUME;
    test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &thread_binding),
            PROTECTED_RPC_OK);
    test_eq(protected_rpc_call(rpc_endpoint, &request, &hardware, &result),
            PROTECTED_RPC_OK);
    test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
    test_eq(result.reply.length, 4);
    test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
    test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    fault_request.words[3] = SEL4_RPC_FAULT_NEEDLE;
    test_eq(protected_rpc_call(
                rpc_endpoint, &fault_request, &hardware, &result),
            PROTECTED_RPC_SERVER_FAULT);
    test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
    test_eq(result.reply.length, 0);
    test_eq(protected_rpc_call(
                rpc_endpoint, &fault_request, &hardware, &result),
            PROTECTED_RPC_REVOKED);
    test_eq(result.reply.length, 0);
    test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint), PROTECTED_RPC_OK);
    test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &thread_binding),
            PROTECTED_RPC_OK);
    for (unsigned call = 0; call < 2; call++) {
        test_eq(protected_rpc_call(rpc_endpoint, &request, &hardware, &result),
                PROTECTED_RPC_OK);
        test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
        test_eq(result.reply.length, 4);
        test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint), PROTECTED_RPC_OK);
    printf("SEL4_RPC_THREAD_FAULT resumed=verified retry=revoked "
           "record=consumed rebind=verified\n");
    printf("SEL4_RPC_FAULT_RECOVERY caller=server-fault retry=revoked "
           "record=consumed rebind=verified\n");
    destroy_rpc_server(env, &server, shadow_stack, shared_base, mailbox_base,
                       &control_endpoint);
    return sel4test_get_result();
#endif
    uint64_t hardware_start = 0;
    for (seL4_Word call = 0;
         call < ADAPTER_WARMUP_CALLS + ADAPTER_MEASURED_CALLS; call++) {
        if (call == ADAPTER_WARMUP_CALLS) {
            hardware_start = read_cycles();
        }
        protected_rpc_status_t call_status = protected_rpc_call(
            rpc_endpoint, &request, &hardware, &result);
        test_eq(call_status, PROTECTED_RPC_OK);
        if (call_status != PROTECTED_RPC_OK) {
            /* One rejected forced-hardware call is conclusive. Avoid turning
             * a transport failure into hundreds of slow serial assertions. */
            test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint),
                    PROTECTED_RPC_OK);
#ifndef SEL4_RPC_FAULT_INJECTION
            cleanup_helper(env, &scheduling_sibling);
            test_eq(vka_cnode_delete(&deletion_probe_path), 0);
            vka_cspace_free_path(&env->vka, deletion_probe_path);
            vka_cspace_free_path(&env->vka, moved_probe_path);
            vka_free_object(&env->vka, &scheduling_trigger);
#endif
            destroy_rpc_server(env, &server, shadow_stack, shared_base,
                               mailbox_base,
                               &control_endpoint);
            return sel4test_get_result();
        }
        test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
        test_eq(result.reply.length, 4);
        test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    const uint64_t hardware_elapsed = read_cycles() - hardware_start;
    for (size_t sample = 0; sample < ADAPTER_DISTRIBUTION_CALLS; sample++) {
        const uint64_t sample_start = read_cycles();
        protected_rpc_status_t status = protected_rpc_call(
            rpc_endpoint, &request, &hardware, &result);
        const uint64_t sample_end = read_cycles();
        hardware_samples[sample] = sample_end - sample_start;
        test_assert(record_cycle_components(
            sample_start, sample_end, &result.reply,
            &hardware_pre_samples[sample], &hardware_service_samples[sample],
            &hardware_post_samples[sample]));
        test_eq(status, PROTECTED_RPC_OK);
        test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
        test_eq(result.reply.length, 4);
        test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    {
        for (unsigned workload = 0; workload < ADAPTER_SWEEP; workload++) {
            for (size_t sample = 0;
                 sample < ADAPTER_WARMUP_CALLS + ADAPTER_NULL_CALLS; sample++) {
                protected_rpc_message_t sweep_req = sweep_request(workload, sample);
                const uint64_t expect = sweep_expect(&sweep_req);
                const uint64_t sample_start = read_cycles();
                protected_rpc_status_t status = protected_rpc_call(
                    rpc_endpoint, &sweep_req, &hardware, &result);
                const uint64_t sample_end = read_cycles();
                if (sample >= ADAPTER_WARMUP_CALLS) {
                    sweep_samples[SWEEP_HARDWARE][workload]
                        [sample - ADAPTER_WARMUP_CALLS] = sample_end - sample_start;
                }
                test_eq(status, PROTECTED_RPC_OK);
                test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
                test_eq(result.reply.words[sweep_reply_index(&sweep_req)], expect);
            }
#ifdef SEL4_RPC_IMMEDIATE_META_PROBE
            for (size_t sample = 0;
                 sample < ADAPTER_WARMUP_CALLS + ADAPTER_NULL_CALLS; sample++) {
                protected_rpc_message_t sweep_req = sweep_request(workload, sample);
                const uint64_t expect = sweep_expect(&sweep_req);
                uint64_t words[4] = {sweep_req.words[0], sweep_req.words[1],
                                     sweep_req.words[2], sweep_req.words[3]};
                const uint64_t sample_start = read_cycles();
                const uint64_t outcome = protected_rpc_blackparrot_raw_call(
                    words, sweep_req.length);
                const uint64_t sample_end = read_cycles();
                if (sample >= ADAPTER_WARMUP_CALLS) {
                    sweep_samples[SWEEP_RAW][workload]
                        [sample - ADAPTER_WARMUP_CALLS] = sample_end - sample_start;
                }
                if (outcome != BP_RPC_OUTCOME_COMPLETED
                    || words[sweep_reply_index(&sweep_req)] != expect) {
                    sweep_failures[SWEEP_RAW][workload]++;
                }
            }
#endif
            printf("SEL4_RPC_SWEEP_PROGRESS workload=%u path=early-meta\n",
                   workload);
            for (size_t sample = 0;
                 sample < ADAPTER_WARMUP_CALLS + ADAPTER_NULL_CALLS; sample++) {
                protected_rpc_message_t sweep_req = sweep_request(workload, sample);
                const uint64_t expect = sweep_expect(&sweep_req);
                uint64_t words[4] = {sweep_req.words[0], sweep_req.words[1],
                                     sweep_req.words[2], sweep_req.words[3]};
                const uint64_t sample_start = read_cycles();
                const uint64_t outcome =
                    protected_rpc_blackparrot_raw_call_early_meta(
                        words, sweep_req.length);
                const uint64_t sample_end = read_cycles();
                if (sample >= ADAPTER_WARMUP_CALLS) {
                    sweep_samples[SWEEP_RAW_EARLY][workload]
                        [sample - ADAPTER_WARMUP_CALLS] = sample_end - sample_start;
                }
                if (outcome != BP_RPC_OUTCOME_COMPLETED
                    || words[sweep_reply_index(&sweep_req)] != expect) {
                    sweep_failures[SWEEP_RAW_EARLY][workload]++;
                }
            }
        }
    }
    {
        kvapp_call_ctx_t kvapp_hardware = {.endpoint = rpc_endpoint,
                                           .options = &hardware};
        test_assert(kvapp_measure("hardware", kvapp_generic, &kvapp_hardware));
    }
    print_sweep();
    {
        protected_rpc_blackparrot_binding_t lean_binding = binding;
        lean_binding.server_entry = lean_entry;
#ifndef CONFIG_BLACKPARROT_RPC_RETARGET
        /* The legacy register-only sweep has stalled on KV GET (RL-073). */
        lean_binding.server_tp = lean_state;
        test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint), PROTECTED_RPC_OK);
        test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &lean_binding),
                PROTECTED_RPC_OK);
        printf("SEL4_RPC_SWEEP_PROGRESS path=lean bound\n");
        for (unsigned workload = 0; workload < ADAPTER_SWEEP; workload++) {
            printf("SEL4_RPC_SWEEP_PROGRESS path=lean workload=%u\n", workload);
            for (size_t sample = 0;
                 sample < ADAPTER_WARMUP_CALLS + ADAPTER_NULL_CALLS; sample++) {
                protected_rpc_message_t sweep_req = sweep_request(workload, sample);
                const uint64_t expect = sweep_expect(&sweep_req);
                uint64_t words[4] = {sweep_req.words[0], sweep_req.words[1],
                                     sweep_req.words[2], sweep_req.words[3]};
                uint64_t reply_meta = 0;
                const uint64_t sample_start = read_cycles();
                const uint64_t outcome = protected_rpc_blackparrot_call_fast(
                    words, sweep_req.length, &reply_meta);
                const uint64_t sample_end = read_cycles();
                if (sample >= ADAPTER_WARMUP_CALLS) {
                    lean_samples[workload][sample - ADAPTER_WARMUP_CALLS] =
                        sample_end - sample_start;
                }
                if (outcome != BP_RPC_OUTCOME_COMPLETED
                    || bp_rpc_reply_status(reply_meta) != PROTECTED_RPC_OK
                    || words[sweep_reply_index(&sweep_req)] != expect) {
                    lean_failures[workload]++;
                }
            }
        }
        for (unsigned workload = 0; workload < ADAPTER_SWEEP; workload++) {
            char name[64];
            snprintf(name, sizeof(name), "sweep/%s/lean-final",
                     sweep_names[workload]);
            print_cycle_distribution(name, lean_samples[workload],
                                     ADAPTER_NULL_CALLS);
            printf("SEL4_RPC_SWEEP_FAILURES path=lean-final workload=%s failed=%u\n",
                   sweep_names[workload], lean_failures[workload]);
        }
        test_assert(kvapp_measure("lean-final", kvapp_lean, NULL));
#endif
        test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint), PROTECTED_RPC_OK);
        lean_binding.server_tp = word_state;
        test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &lean_binding),
                PROTECTED_RPC_OK);
        for (unsigned workload = 0; workload < ADAPTER_SWEEP; workload++) {
            uint64_t samples[ADAPTER_NULL_CALLS];
            uint64_t first = 0;
            for (size_t i = 0; i < ADAPTER_WARMUP_CALLS + ADAPTER_NULL_CALLS; i++) {
                protected_rpc_message_t message = sweep_request(workload, i);
                const uint64_t expected = sweep_expect(&message);
                const unsigned index = sweep_reply_index(&message);
                const uint64_t start = read_cycles();
                const protected_rpc_word_result_t call =
                    protected_rpc_call_words(rpc_endpoint, &message);
                const uint64_t elapsed = read_cycles() - start;
                test_eq(call.disposition, PROTECTED_RPC_ATTEMPT_COMPLETED);
                test_eq(call.status, PROTECTED_RPC_OK);
                test_assert(message.length > index);
                test_eq(message.words[index], expected);
                if (i == 0) {
                    first = elapsed;
                }
                if (i >= ADAPTER_WARMUP_CALLS) {
                    samples[i - ADAPTER_WARMUP_CALLS] = elapsed;
                }
            }
            char name[64];
            snprintf(name, sizeof(name), "sweep/%s/checked-words", sweep_names[workload]);
            printf("SEL4_RPC_FIRST_SAMPLE path=%s cycles=%" PRIu64 "\n", name, first);
            print_cycle_distribution(name, samples, ADAPTER_NULL_CALLS);
        }
        {
            protected_rpc_endpoint_t kvapp_endpoint = rpc_endpoint;
            test_assert(kvapp_measure("checked-words", kvapp_checked,
                                      &kvapp_endpoint));
            test_assert(kvapp_lease_sweep(kvapp_endpoint, &lean_binding));
        }
        test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint), PROTECTED_RPC_OK);
        test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &binding),
                PROTECTED_RPC_OK);
    }
    for (size_t sample = 0; sample < ADAPTER_L1D_COLD_CALLS; sample++) {
        flush_l1_data_cache();
        const uint64_t sample_start = read_cycles();
        protected_rpc_status_t status = protected_rpc_call(
            rpc_endpoint, &request, &hardware, &result);
        hardware_l1d_cold_samples[sample] = read_cycles() - sample_start;
        test_eq(status, PROTECTED_RPC_OK);
        test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
        test_eq(result.reply.length, 4);
        test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    for (size_t sample = 0; sample < ADAPTER_HIERARCHY_COLD_CALLS; sample++) {
        evict_data_cache_hierarchy();
        const uint64_t sample_start = read_cycles();
        protected_rpc_status_t status = protected_rpc_call(
            rpc_endpoint, &request, &hardware, &result);
        hardware_hierarchy_cold_samples[sample] = read_cycles() - sample_start;
        test_eq(status, PROTECTED_RPC_OK);
        test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
        test_eq(result.reply.length, 4);
        test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    }

#ifndef SEL4_RPC_FAULT_INJECTION
    /* All scheduling/lifecycle probes are untimed and follow every hardware
     * sample. Each revocation must reject the old generation before a fresh
     * BIND and complete normal bounded-search operation can succeed. */
    for (unsigned probe = 0; probe < 6; probe++) {
        if (probe == 0) {
            seL4_SetMR(0, scheduling_token);
            seL4_MessageInfo_t probe_reply = seL4_Call(
                scheduling_trigger.cptr, seL4_MessageInfo_new(0, 0, 0, 1));
            test_eq(seL4_MessageInfo_get_label(probe_reply), 0);
            test_eq(seL4_MessageInfo_get_length(probe_reply), 1);
            test_eq(seL4_GetMR(0), BP_RPC_OUTCOME_REVOKED);
        } else if (probe == 1) {
            test_eq(protected_rpc_call(rpc_endpoint, &request, &software,
                                       &result), PROTECTED_RPC_OK);
            test_eq(result.path, PROTECTED_RPC_PATH_SOFTWARE);
            test_eq(result.reply.length, 4);
            test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
            test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
        } else if (probe == 2) {
            seL4_UserContext registers = {0};
            test_eq(seL4_TCB_ReadRegisters(server.thread.tcb.cptr, false,
                                           0, 1, &registers), seL4_NoError);
        } else if (probe == 3) {
            /* No caps were derived from this duplicate. Revoke must end the
             * lease even when its ordinary descendant deletion loop is empty. */
            test_eq(vka_cnode_revoke(&deletion_probe_path), seL4_NoError);
        } else if (probe == 4) {
            test_eq(vka_cnode_move(&moved_probe_path, &deletion_probe_path),
                    seL4_NoError);
            vka_cspace_free_path(&env->vka, deletion_probe_path);
        } else {
            /* Other endpoint copies remain live, so this is nonfinal cap
             * deletion rather than endpoint destruction. */
            test_eq(vka_cnode_delete(&moved_probe_path), seL4_NoError);
            vka_cspace_free_path(&env->vka, moved_probe_path);
        }
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
        /* Another thread running or ordinary IPC to the server only parks
         * the descriptor: the caller's next hardware call succeeds with its
         * original token and no BIND. Authority changes still revoke. */
        const int parked_only = probe <= 1;
#else
        const int parked_only = 0;
#endif
        if (parked_only) {
            test_eq(protected_rpc_call(rpc_endpoint, &request, &hardware,
                                       &result), PROTECTED_RPC_OK);
            test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
        } else if (probe == 2) {
            protected_rpc_message_t message = request;
            const protected_rpc_word_result_t call =
                protected_rpc_call_words(rpc_endpoint, &message);
            test_eq(call.disposition, PROTECTED_RPC_ATTEMPT_FALLBACK_SAFE);
            test_eq(call.status, PROTECTED_RPC_REVOKED);
            test_eq(message.length, 0);
            for (size_t i = 0; i < PROTECTED_RPC_MAX_WORDS; i++) {
                test_eq(message.words[i], 0);
            }
        } else {
            test_eq(protected_rpc_call(rpc_endpoint, &request, &hardware,
                                       &result), PROTECTED_RPC_REVOKED);
            test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
            test_eq(result.reply.length, 0);
        }
        if (probe == 0) {
            test_eq(wait_for_helper(&scheduling_sibling), 0);
            cleanup_helper(env, &scheduling_sibling);
            vka_free_object(&env->vka, &scheduling_trigger);
        }
        if (!parked_only || probe == 0) {
            /* Probe 0's helper cleanup unmaps its stack from this VSpace,
             * which revokes by design after the parked call succeeded. */
            if (parked_only) {
                test_eq(protected_rpc_call(rpc_endpoint, &request, &hardware,
                                           &result), PROTECTED_RPC_REVOKED);
            }
            test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &binding),
                    PROTECTED_RPC_OK);
        }
        test_eq(protected_rpc_call(rpc_endpoint, &request, &hardware, &result),
                PROTECTED_RPC_OK);
        test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
        test_eq(result.reply.length, 4);
        test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    printf("SEL4_RPC_SCHEDULING sibling=denied software-expiry=verified "
           "tcb-control=verified cap-delete=verified rebind=verified\n");
    printf("SEL4_RPC_AUTHORITY revoke=verified move=verified rebind=verified\n");
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    {
        /* A second process with its own badged endpoint capability binds to
         * the same prepared server; both clients alternate hardware calls
         * through seL4_Yield, so every switch retargets the descriptor. */
        sel4utils_process_t client2 = {0};
        sel4utils_process_config_t c2config = process_config_default_simple(
            &env->simple, ADAPTER_BP_SERVER_IMAGE, OUR_PRIO);
        c2config = process_config_asid_pool(c2config, env->asid_pool);
        c2config = process_config_create_cnode(c2config, 10);
        vka_object_t c2fault = {.cptr = env->endpoint};
        c2config = process_config_fault_endpoint(c2config, c2fault);
        test_eq(sel4utils_configure_process_custom(
                    &client2, &env->vka, &env->vspace, c2config), 0);
        vka_object_t c2control = {0};
        test_eq(vka_alloc_endpoint(&env->vka, &c2control), 0);
        const seL4_CPtr client2_endpoint = sel4utils_mint_cap_to_process(
            &client2, endpoint_path, seL4_CapRights_new(true, false, false, true),
            ADAPTER_SECOND_CLIENT_BADGE);
        cspacepath_t c2control_path;
        vka_cspace_make_path(&env->vka, c2control.cptr, &c2control_path);
        const seL4_CPtr client2_control =
            sel4utils_copy_path_to_process(&client2, c2control_path);
        test_assert(client2_endpoint != 0 && client2_control != 0);
        char c2strings[4][WORD_STRING_SIZE];
        char *c2args[4];
        sel4utils_create_word_args(c2strings, c2args, 4, client2_endpoint,
                                   (seL4_Word)ADAPTER_MULTI_CLIENT_CALLS,
                                   client2_control,
                                   (seL4_Word)SEL4_RPC_SECOND_CLIENT_MAGIC);
        /* The owner explicitly offers only the fixed word service. Its
         * handler accepts scalar operations and has no region resolver. */
        protected_rpc_blackparrot_binding_t offered = binding;
        offered.region = (protected_rpc_blackparrot_region_binding_t){0};
        offered.server_entry = lean_entry;
        offered.server_tp = word_state;
        offered.flags = PROTECTED_RPC_BLACKPARROT_BIND_ALLOW_JOIN;
        /* Spawn suspended so its argument mappings finish before installation.
         * The second client first runs after the opt-in lease is published. */
        test_eq(sel4utils_spawn_process_v(&client2, &env->vka, &env->vspace,
                                          4, c2args, 0), 0);
        (void)protected_rpc_call(rpc_endpoint, &request, &hardware, &result);
        test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &offered), PROTECTED_RPC_OK);
        test_eq(seL4_TCB_Resume(client2.thread.tcb.cptr), seL4_NoError);
        protected_rpc_message_t null_request = {.length = 1, .words = {41}};
        uint64_t multi_samples[ADAPTER_MULTI_CLIENT_CALLS];
        for (unsigned call = 0; call < ADAPTER_MULTI_CLIENT_CALLS; call++) {
            const uint64_t sample_start = read_cycles();
            const protected_rpc_status_t status = protected_rpc_call(
                rpc_endpoint, &null_request, &hardware, &result);
            seL4_Yield();
            multi_samples[call] = read_cycles() - sample_start;
            test_eq(status, PROTECTED_RPC_OK);
            test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
            test_eq(result.reply.words[0], 42);
        }
        seL4_Word c2badge = 0;
        const seL4_MessageInfo_t c2done = seL4_Recv(c2control.cptr, &c2badge);
        test_eq(seL4_MessageInfo_get_label(c2done),
                (seL4_Word)ADAPTER_MULTI_CLIENT_CALLS);
        /* The ordinary client retired only its own token. */
        test_eq(protected_rpc_call(rpc_endpoint, &null_request, &hardware, &result), PROTECTED_RPC_OK);
        test_eq(result.reply.words[0], 42);
        test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint), PROTECTED_RPC_OK);
        sel4utils_destroy_process(&client2, &env->vka);
        vka_free_object(&env->vka, &c2control);

        /* Two TCBs now share both CSpace and VSpace. Finish creating their
         * mappings before publishing the lease, then alternate checked calls. */
        helper_thread_t sibling;
        vka_object_t trigger;
        test_eq(vka_alloc_endpoint(&env->vka, &trigger), 0);
        create_helper_thread(env, &sibling);
        set_helper_priority(env, &sibling, OUR_PRIO);
        start_helper(env, &sibling, (helper_fn_t)joined_sibling_calls, trigger.cptr,
                     rpc_endpoint.opaque, ADAPTER_MULTI_CLIENT_CALLS, 0);
        seL4_Yield();
        test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &offered), PROTECTED_RPC_OK);
        seL4_Send(trigger.cptr, seL4_MessageInfo_new(0, 0, 0, 0));
        for (unsigned call = 0; call < ADAPTER_MULTI_CLIENT_CALLS; call++) {
            protected_rpc_message_t msg = null_request;
            protected_rpc_word_result_t r = protected_rpc_call_words(rpc_endpoint, &msg);
            test_eq(r.disposition, PROTECTED_RPC_ATTEMPT_COMPLETED);
            test_eq(r.status, PROTECTED_RPC_OK);
            test_eq(msg.length, 1);
            test_eq(msg.words[0], 42);
            seL4_Yield();
        }
        test_eq(wait_for_helper(&sibling), 0);
        test_eq(protected_rpc_call(rpc_endpoint, &null_request, &hardware, &result), PROTECTED_RPC_OK);
        test_eq(result.reply.words[0], 42);
        test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint), PROTECTED_RPC_OK);
        cleanup_helper(env, &sibling);
        vka_free_object(&env->vka, &trigger);
        printf("SEL4_RPC_SHARED_VSPACE clients=2 calls_each=%u owner-after-detach=42\n",
               (unsigned)ADAPTER_MULTI_CLIENT_CALLS);

        test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &binding), PROTECTED_RPC_OK);
        printf("SEL4_RPC_ENDPOINT_JOIN owner-opt-in=1 endpoint-rights=send+grant-reply "
               "server-tcb-transferred=0 calls=%u\n", (unsigned)ADAPTER_MULTI_CLIENT_CALLS);
        print_cycle_distribution("multi-client/call-plus-yield", multi_samples,
                                 ADAPTER_MULTI_CLIENT_CALLS);
        printf("SEL4_RPC_MULTI_CLIENT clients=2 calls_each=%u second_badge=%u "
               "retarget=verified\n", (unsigned)ADAPTER_MULTI_CLIENT_CALLS,
               (unsigned)ADAPTER_SECOND_CLIENT_BADGE);
    }
#endif
#endif

    /* Mapping any page into a bound VSpace must synchronously revoke before
     * the mapping becomes visible.  The first stale-token call reports that
     * execution did not begin and clears the adapter's local association;
     * a fresh generation can then bind and execute normally. */
    void *revocation_probe = vspace_new_pages(
        &env->vspace, seL4_AllRights, 1, seL4_PageBits);
    test_assert(revocation_probe != NULL);
    if (revocation_probe == NULL) {
        test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint),
                PROTECTED_RPC_OK);
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           mailbox_base, &control_endpoint);
        return sel4test_get_result();
    }
    test_eq(protected_rpc_call(rpc_endpoint, &request, &hardware, &result),
            PROTECTED_RPC_REVOKED);
    test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
    test_eq(result.reply.length, 0);

    bind_status = protected_rpc_blackparrot_bind(rpc_endpoint, &binding);
    test_eq(bind_status, PROTECTED_RPC_OK);
    if (bind_status != PROTECTED_RPC_OK) {
        vspace_unmap_pages(&env->vspace, revocation_probe, 1,
                           seL4_PageBits, VSPACE_FREE);
        destroy_rpc_server(env, &server, shadow_stack, shared_base,
                           mailbox_base, &control_endpoint);
        return sel4test_get_result();
    }
    test_eq(protected_rpc_call(rpc_endpoint, &request, &hardware, &result),
            PROTECTED_RPC_OK);
    test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
    test_eq(result.reply.length, 4);
    test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
    test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);

    test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint), PROTECTED_RPC_OK);
    vspace_unmap_pages(&env->vspace, revocation_probe, 1,
                       seL4_PageBits, VSPACE_FREE);
    printf("SEL4_RPC_LIFECYCLE map-revoke=verified stale-token=verified "
           "rebind=verified\n");

#if !defined(SEL4_RPC_FAULT_INJECTION) && !defined(SEL4_RPC_SKIP_THREAD_RESUME)
    test_eq(test_thread_resume_operations(
                rpc_endpoint, &binding, hardware_thread_entry, &request), 0);
#endif

    /* Each invocation starts at the fixed entry. Verify that ordinary worker
     * startup and both protected calls address the same language TLS object. */
    protected_rpc_blackparrot_binding_t library_binding = binding;
    library_binding.server_entry = library_entry;
    library_binding.server_tp = library_state;
    test_eq(protected_rpc_blackparrot_bind(rpc_endpoint, &library_binding), PROTECTED_RPC_OK);
    for (unsigned i = 0; i < 2; i++) {
        protected_rpc_message_t tick = {.length = 1, .words = {1}};
        test_eq(protected_rpc_call(rpc_endpoint, &tick, &hardware, &result), PROTECTED_RPC_OK);
        test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);
        test_eq(result.reply.length, 1);
        test_eq(result.reply.words[0], 74 + i);
    }
    test_eq(protected_rpc_blackparrot_unbind(rpc_endpoint), PROTECTED_RPC_OK);
    printf("SEL4_RPC_LIBRARY_TLS initialized=73 replies=74,75\n");

    /* With the binding revoked, AUTO must make one precise non-executed
     * hardware attempt and then reach the same service through ordinary IPC. */
    const protected_rpc_call_options_t fallback = {
        .route = PROTECTED_RPC_ROUTE_AUTO,
    };
    const uint64_t fallback_start = read_cycles();
    for (seL4_Word call = 0; call < ADAPTER_BP_FALLBACK_CALLS; call++) {
        test_eq(protected_rpc_call(rpc_endpoint, &request, &fallback, &result),
                PROTECTED_RPC_OK);
        test_eq(result.path, PROTECTED_RPC_PATH_SOFTWARE);
        test_eq(result.reply.length, 4);
        test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    }
    const uint64_t fallback_elapsed = read_cycles() - fallback_start;
    seL4_MessageInfo_t finished = seL4_Recv(control_endpoint.cptr, &badge);
    test_eq(seL4_MessageInfo_get_label(finished), PROTECTED_RPC_OK);
    test_eq(seL4_MessageInfo_get_length(finished), 0);

    destroy_rpc_server(env, &server, shadow_stack, shared_base, mailbox_base,
                       &control_endpoint);
    printf("SEL4_RPC_CALLER_BADGE value=%" PRIu64
           " software=verified hardware=verified\n",
           (uint64_t)SEL4_RPC_SEARCH_CALLER_BADGE);
    printf("SEL4_RPC_WORKLOAD name=libc-bounded-search bytes=%u\n",
           ADAPTER_SEARCH_BYTES);
    printf("SEL4_RPC_ADAPTER path=in-process calls=%u total_cycles=%" PRIu64
           " cycles_per_call=%" PRIu64 "\n",
           ADAPTER_MEASURED_CALLS, direct_elapsed,
           direct_elapsed / ADAPTER_MEASURED_CALLS);
    printf("SEL4_RPC_ADAPTER path=hardware calls=%u total_cycles=%" PRIu64
           " cycles_per_call=%" PRIu64 "\n",
           ADAPTER_MEASURED_CALLS, hardware_elapsed,
           hardware_elapsed / ADAPTER_MEASURED_CALLS);
    printf("SEL4_RPC_ADAPTER path=software calls=%u total_cycles=%" PRIu64
           " cycles_per_call=%" PRIu64 "\n",
           ADAPTER_BP_SOFTWARE_CALLS, software_elapsed,
           software_elapsed / ADAPTER_BP_SOFTWARE_CALLS);
    printf("SEL4_RPC_ADAPTER path=notification calls=%u total_cycles=%" PRIu64
           " cycles_per_call=%" PRIu64 "\n",
           ADAPTER_NOTIFICATION_CALLS, notification_elapsed,
           notification_elapsed / ADAPTER_NOTIFICATION_CALLS);
    printf("SEL4_RPC_ADAPTER path=software-fallback calls=%u total_cycles=%" PRIu64
           " cycles_per_call=%" PRIu64 "\n",
           ADAPTER_BP_FALLBACK_CALLS, fallback_elapsed,
           fallback_elapsed / ADAPTER_BP_FALLBACK_CALLS);

    print_cycle_distribution("in-process", direct_samples,
                             ADAPTER_DISTRIBUTION_CALLS);
    print_cycle_distribution("hardware", hardware_samples,
                             ADAPTER_DISTRIBUTION_CALLS);
    print_cycle_distribution("software", software_samples,
                             ADAPTER_DISTRIBUTION_CALLS);
    print_cycle_distribution("notification", notification_samples,
                             ADAPTER_DISTRIBUTION_CALLS);
    printf("SEL4_RPC_TIMEBASE counter=blackparrot-global-cycle-csr-0xcc0 "
           "scope=core-wide\n");
    print_cycle_components("in-process", direct_pre_samples,
                           direct_service_samples, direct_post_samples,
                           ADAPTER_DISTRIBUTION_CALLS);
    print_cycle_components("hardware", hardware_pre_samples,
                           hardware_service_samples, hardware_post_samples,
                           ADAPTER_DISTRIBUTION_CALLS);
    print_cycle_components("software", software_pre_samples,
                           software_service_samples, software_post_samples,
                           ADAPTER_DISTRIBUTION_CALLS);
    print_cycle_components("notification", notification_pre_samples,
                           notification_service_samples,
                           notification_post_samples,
                           ADAPTER_DISTRIBUTION_CALLS);
    printf("SEL4_RPC_NOTIFICATION_BASELINE mailbox=shared-rw "
           "data-region=server-ro request-signal=notification "
           "reply-signal=notification\n");
    printf("SEL4_RPC_CACHE_STATE kind=l1d-cold lower-cache=warm "
           "method=blackparrot-flush-all samples=%u\n",
           ADAPTER_L1D_COLD_CALLS);
    print_cycle_distribution("l1d-cold/in-process", direct_l1d_cold_samples,
                             ADAPTER_L1D_COLD_CALLS);
    print_cycle_distribution("l1d-cold/hardware", hardware_l1d_cold_samples,
                             ADAPTER_L1D_COLD_CALLS);
    print_cycle_distribution("l1d-cold/software", software_l1d_cold_samples,
                             ADAPTER_L1D_COLD_CALLS);
    print_cycle_distribution("l1d-cold/notification",
                             notification_l1d_cold_samples,
                             ADAPTER_L1D_COLD_CALLS);
    printf("SEL4_RPC_CACHE_STATE kind=data-hierarchy-cold l1d=cold l2=cold "
           "l1i=warm dram-row=uncontrolled method=4x-l2-evict samples=%u\n",
           ADAPTER_HIERARCHY_COLD_CALLS);
    print_cycle_distribution("data-hierarchy-cold/in-process",
                             direct_hierarchy_cold_samples,
                             ADAPTER_HIERARCHY_COLD_CALLS);
    print_cycle_distribution("data-hierarchy-cold/hardware",
                             hardware_hierarchy_cold_samples,
                             ADAPTER_HIERARCHY_COLD_CALLS);
    print_cycle_distribution("data-hierarchy-cold/software",
                             software_hierarchy_cold_samples,
                             ADAPTER_HIERARCHY_COLD_CALLS);
    print_cycle_distribution("data-hierarchy-cold/notification",
                             notification_hierarchy_cold_samples,
                             ADAPTER_HIERARCHY_COLD_CALLS);
    return 0;
}
#endif

#if defined(SEL4TEST_RPC_ONLY) && !defined(CONFIG_PLAT_BLACKPARROT)
/* Qualify the dedicated server image and control handshake under fast QEMU.
 * BlackParrot runs the same image through the hardware/fallback gate above. */
static int test_dedicated_search_server_software(env_t env)
{
    sel4utils_process_t server = {0};
    seL4_CPtr endpoint = vka_alloc_endpoint_leaky(&env->vka);
    test_assert(endpoint != 0);

    vka_object_t control_endpoint = {0};
    test_eq(vka_alloc_endpoint(&env->vka, &control_endpoint), 0);
    if (control_endpoint.cptr == 0) {
        return sel4test_get_result();
    }

    sel4utils_process_config_t config = process_config_default_simple(
        &env->simple, ADAPTER_BP_SERVER_IMAGE, OUR_PRIO);
    config = process_config_asid_pool(config, env->asid_pool);
    config = process_config_create_cnode(config, 10);
    vka_object_t fault_endpoint = {.cptr = env->endpoint};
    config = process_config_fault_endpoint(config, fault_endpoint);
    int error = sel4utils_configure_process_custom(
        &server, &env->vka, &env->vspace, config);
    test_eq(error, 0);
    if (error != 0) {
        vka_free_object(&env->vka, &control_endpoint);
        return sel4test_get_result();
    }

    void *shared_base = vspace_new_pages(
        &env->vspace, seL4_AllRights, 1, seL4_PageBits);
    test_assert(shared_base != NULL);
    if (shared_base == NULL) {
        destroy_rpc_server(env, &server, NULL, NULL, NULL, &control_endpoint);
        return sel4test_get_result();
    }
    memset(shared_base, 'a', ADAPTER_SEARCH_BYTES);
    ((unsigned char *)shared_base)[ADAPTER_SEARCH_BYTES - 1] =
        (unsigned char)ADAPTER_SEARCH_NEEDLE;
    void *server_shared_base = vspace_share_mem(
        &env->vspace, &server.vspace, shared_base, 1, seL4_PageBits,
        seL4_CapRights_new(false, false, true, false), true);
    test_assert(server_shared_base != NULL);
    if (server_shared_base == NULL) {
        destroy_rpc_server(env, &server, NULL, shared_base, NULL,
                           &control_endpoint);
        return sel4test_get_result();
    }

    cspacepath_t endpoint_path;
    vka_cspace_make_path(&env->vka, endpoint, &endpoint_path);
    const seL4_CPtr remote_endpoint =
        sel4utils_copy_path_to_process(&server, endpoint_path);
    cspacepath_t control_path;
    vka_cspace_make_path(&env->vka, control_endpoint.cptr, &control_path);
    const seL4_CPtr remote_control =
        sel4utils_copy_path_to_process(&server, control_path);
    test_assert(remote_endpoint != (seL4_CPtr)-1);
    test_assert(remote_control != (seL4_CPtr)-1);
    if (remote_endpoint == (seL4_CPtr)-1
        || remote_control == (seL4_CPtr)-1) {
        destroy_rpc_server(env, &server, NULL, shared_base, NULL,
                           &control_endpoint);
        return sel4test_get_result();
    }

    char arg_strings[ADAPTER_SOFTWARE_SERVER_ARGS][WORD_STRING_SIZE];
    char *args[ADAPTER_SOFTWARE_SERVER_ARGS];
    sel4utils_create_word_args(arg_strings, args, ADAPTER_SOFTWARE_SERVER_ARGS,
                               remote_endpoint, remote_control,
                               (seL4_Word)server_shared_base,
                               ADAPTER_REGION_TOKEN);
    error = sel4utils_spawn_process_v(&server, &env->vka, &env->vspace,
                                      ADAPTER_SOFTWARE_SERVER_ARGS, args, 1);
    test_eq(error, 0);
    if (error != 0) {
        destroy_rpc_server(env, &server, NULL, shared_base, NULL,
                           &control_endpoint);
        return sel4test_get_result();
    }

    seL4_Word badge = 0;
    seL4_MessageInfo_t ready = seL4_Recv(control_endpoint.cptr, &badge);
    test_eq(seL4_MessageInfo_get_label(ready), 0);
#if defined(CONFIG_PLAT_BLACKPARROT)
    test_eq(seL4_MessageInfo_get_length(ready), 9);
#else
    test_eq(seL4_MessageInfo_get_length(ready), 3);
#endif
#if defined(CONFIG_PLAT_BLACKPARROT)
    test_assert(seL4_GetMR(0) != 0);
    test_assert(seL4_GetMR(1) != 0);
    test_assert(seL4_GetMR(2) != 0);
#endif

    const protected_rpc_endpoint_t rpc_endpoint = {.opaque = endpoint};
    const protected_rpc_call_options_t software = {
        .route = PROTECTED_RPC_ROUTE_SOFTWARE,
    };
    protected_rpc_message_t request = {0};
    const protected_rpc_buffer_ref_t search_ref = {
        .region = {.opaque = ADAPTER_REGION_TOKEN},
        .offset = 0,
        .length = ADAPTER_SEARCH_BYTES,
    };
    test_assert(protected_rpc_encode_buffer(&request, 0, search_ref));
    request.words[3] = ADAPTER_SEARCH_NEEDLE;
    request.length = 4;
    protected_rpc_call_result_t result;
    uint64_t start = 0;
    uint64_t elapsed = 0;
    for (seL4_Word call = 0;
         call < SEL4_RPC_SEARCH_SOFTWARE_REQUESTS; call++) {
        if (call == ADAPTER_WARMUP_CALLS) {
            start = read_cycles();
        } else if (call == ADAPTER_WARMUP_CALLS
                           + ADAPTER_BP_SOFTWARE_CALLS) {
            elapsed = read_cycles() - start;
        }
        test_eq(protected_rpc_call(rpc_endpoint, &request, &software, &result),
                PROTECTED_RPC_OK);
        test_eq(result.path, PROTECTED_RPC_PATH_SOFTWARE);
        test_eq(result.reply.length, 4);
        test_eq(result.reply.words[0], ADAPTER_SEARCH_BYTES - 1);
        test_eq(result.reply.words[1], ADAPTER_SEARCH_BYTES);
    }

    seL4_MessageInfo_t finished = seL4_Recv(control_endpoint.cptr, &badge);
    test_eq(seL4_MessageInfo_get_label(finished), PROTECTED_RPC_OK);
    test_eq(seL4_MessageInfo_get_length(finished), 0);
    destroy_rpc_server(env, &server, NULL, shared_base, NULL,
                       &control_endpoint);

    printf("SEL4_RPC_WORKLOAD name=libc-bounded-search bytes=%u\n",
           ADAPTER_SEARCH_BYTES);
    printf("SEL4_RPC_ADAPTER path=software-dedicated calls=%u total_cycles=%"
           PRIu64 " cycles_per_call=%" PRIu64 "\n",
           ADAPTER_BP_SOFTWARE_CALLS, elapsed,
           elapsed / ADAPTER_BP_SOFTWARE_CALLS);
    return sel4test_get_result();
}
#endif

static int test_sel4_rpc_adapter(env_t env)
{
#if defined(CONFIG_PLAT_BLACKPARROT)
    /* The cycle-accurate model runs the focused hardware/fallback gate; QEMU
     * retains the larger shared-buffer software regression below. */
    test_eq(test_blackparrot_hardware_binding(env), 0);
    return sel4test_get_result();
#elif defined(SEL4TEST_RPC_ONLY)
    return test_dedicated_search_server_software(env);
#else

    helper_thread_t server;
    cspacepath_t endpoint_path;
    seL4_CPtr endpoint = vka_alloc_endpoint_leaky(&env->vka);
    test_assert(endpoint != 0);

    void *shared_base = vspace_new_pages(&env->vspace, seL4_AllRights, 1,
                                         seL4_PageBits);
    test_assert(shared_base != NULL);
    volatile seL4_Word *shared = shared_base;
    shared[0] = 10;
    shared[1] = 20;
    adapter_server_private_counter = 0;

    create_helper_process(env, &server);
    set_helper_priority(env, &server, OUR_PRIO);
    void *server_shared_base = vspace_share_mem(
        &env->vspace, &server.process.vspace, shared_base, 1, seL4_PageBits,
        seL4_AllRights, true);
    test_assert(server_shared_base != NULL);

    vka_cspace_make_path(&env->vka, endpoint, &endpoint_path);
    const seL4_CPtr remote_endpoint =
        sel4utils_copy_path_to_process(&server.process, endpoint_path);
    test_assert(remote_endpoint != (seL4_CPtr)-1);
    start_helper(env, &server, (helper_fn_t)adapter_server,
                 remote_endpoint, (seL4_Word)server_shared_base, 0, 0);

    const protected_rpc_endpoint_t rpc_endpoint = {.opaque = endpoint};
    protected_rpc_call_options_t options = {
        .route = PROTECTED_RPC_ROUTE_HARDWARE,
    };
    protected_rpc_message_t request = {0};
    protected_rpc_call_result_t result;

    test_eq(protected_rpc_call(rpc_endpoint, &request, &options, &result),
            PROTECTED_RPC_UNSUPPORTED);
    test_eq(result.path, PROTECTED_RPC_PATH_HARDWARE);

    options.route = PROTECTED_RPC_ROUTE_SOFTWARE;
    protected_rpc_buffer_ref_t invalid = {
        .region = {.opaque = ADAPTER_REGION_TOKEN},
        .offset = BIT(seL4_PageBits) - 4,
        .length = sizeof(seL4_Word),
    };
    test_assert(protected_rpc_encode_buffer(&request, 0, invalid));
    request.words[3] = 1;
    request.length = 4;
    test_eq(protected_rpc_call(rpc_endpoint, &request, &options, &result),
            PROTECTED_RPC_INVALID_ARGUMENT);
    test_eq(result.path, PROTECTED_RPC_PATH_SOFTWARE);

    invalid.region.opaque++;
    invalid.offset = 0;
    test_assert(protected_rpc_encode_buffer(&request, 0, invalid));
    request.words[3] = 1;
    request.length = 4;
    test_eq(protected_rpc_call(rpc_endpoint, &request, &options, &result),
            PROTECTED_RPC_REVOKED);

    seL4_Word expected[2] = {10, 20};
    uint64_t start = 0;
    for (seL4_Word call = 0; call < ADAPTER_VALID_CALLS; call++) {
        const size_t index = call & 1;
        const seL4_Word delta = 3 + call;
        const protected_rpc_buffer_ref_t ref = {
            .region = {.opaque = ADAPTER_REGION_TOKEN},
            .offset = index * sizeof(seL4_Word),
            .length = sizeof(seL4_Word),
        };
        request.length = 0;
        test_assert(protected_rpc_encode_buffer(&request, 0, ref));
        request.words[3] = delta;
        request.length = 4;

        if (call == ADAPTER_WARMUP_CALLS) {
            start = read_cycles();
        }
        test_eq(protected_rpc_call(rpc_endpoint, &request, &options, &result),
                PROTECTED_RPC_OK);

        expected[index] += delta + call + 1;
        test_eq(result.path, PROTECTED_RPC_PATH_SOFTWARE);
        test_eq(result.reply.length, 2);
        test_eq(result.reply.words[0], expected[index]);
        test_eq(result.reply.words[1], call + 1);
        test_eq(shared[index], expected[index]);
    }
    const uint64_t elapsed = read_cycles() - start;

    test_eq(wait_for_helper(&server), PROTECTED_RPC_OK);
    test_eq(adapter_server_private_counter, 0);
    cleanup_helper(env, &server);
    vspace_unmap_pages(&env->vspace, shared_base, 1, seL4_PageBits,
                       VSPACE_FREE);

    printf("SEL4_RPC_ADAPTER path=software calls=%u total_cycles=%" PRIu64
           " cycles_per_call=%" PRIu64 "\n",
           ADAPTER_MEASURED_CALLS, elapsed,
           elapsed / ADAPTER_MEASURED_CALLS);
    return sel4test_get_result();
#endif
}

DEFINE_TEST(SEL4IPCRPC0002,
            "Backend-neutral protected RPC over ordinary seL4 IPC",
            test_sel4_rpc_adapter,
            !config_set(CONFIG_KERNEL_MCS))
