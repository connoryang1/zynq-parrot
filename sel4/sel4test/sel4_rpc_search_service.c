#include <stdint.h>
#include <string.h>
#include <sel4/config.h>

#include "sel4_rpc_search_service.h"

static inline uint64_t search_read_cycles(void)
{
    uint64_t value;
#ifdef CONFIG_PLAT_BLACKPARROT
    /* rdcycle is intentionally unavailable in the clean protected-server CSR
     * image. BlackParrot's 0xCC0 counter is core-wide and is therefore also
     * the correct common timebase across caller/server context transitions. */
    __asm__ volatile("csrr %0, 0xcc0" : "=r"(value) : : "memory");
#else
    __asm__ volatile("rdcycle %0" : "=r"(value) : : "memory");
#endif
    return value;
}

/* Server-private key-value table: open addressing over 4,096 slots with
 * 2,048 resident keys, populated deterministically on first use. A GET is
 * the canonical small operation of an isolated storage component. */
#define SEL4_RPC_KV_SLOTS 4096u
static uint64_t kv_keys[SEL4_RPC_KV_SLOTS];
static uint64_t kv_values[SEL4_RPC_KV_SLOTS];
static int kv_ready;

static inline uint64_t kv_hash(uint64_t key)
{
    key ^= key >> 33;
    key *= UINT64_C(0xff51afd7ed558ccd);
    key ^= key >> 33;
    return key;
}

static void kv_init(void)
{
    for (uint64_t i = 1; i <= SEL4_RPC_KV_SLOTS / 2; i++) {
        const uint64_t key = i * UINT64_C(0x9e3779b97f4a7c15);
        uint64_t slot = kv_hash(key) & (SEL4_RPC_KV_SLOTS - 1);
        while (kv_keys[slot] != 0) {
            slot = (slot + 1) & (SEL4_RPC_KV_SLOTS - 1);
        }
        kv_keys[slot] = key;
        kv_values[slot] = key ^ UINT64_C(0x5a5a5a5a5a5a5a5a);
    }
    kv_ready = 1;
}

uint64_t sel4_rpc_kv_key(uint64_t index)
{
    return (1 + index % (SEL4_RPC_KV_SLOTS / 2)) * UINT64_C(0x9e3779b97f4a7c15);
}

protected_rpc_status_t sel4_rpc_kv_get(uint64_t op, uint64_t key,
                                       protected_rpc_message_t *reply)
{
    if (op != SEL4_RPC_OP_KV_GET) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    if (!kv_ready) {
        kv_init();
    }
    uint64_t slot = kv_hash(key) & (SEL4_RPC_KV_SLOTS - 1);
    for (unsigned probe = 0; probe < SEL4_RPC_KV_SLOTS; probe++) {
        if (kv_keys[slot] == key) {
            reply->length = 2;
            reply->words[0] = 1;
            reply->words[1] = kv_values[slot];
            return PROTECTED_RPC_OK;
        }
        if (kv_keys[slot] == 0) {
            break;
        }
        slot = (slot + 1) & (SEL4_RPC_KV_SLOTS - 1);
    }
    reply->length = 2;
    reply->words[0] = 0;
    reply->words[1] = 0;
    return PROTECTED_RPC_OK;
}

/* Calibrated dependent compute kernel: `iterations` xorshift steps. Used to
 * sweep useful work per call independently of memory behaviour. */
protected_rpc_status_t sel4_rpc_compute(uint64_t op, uint64_t iterations,
                                        protected_rpc_message_t *reply)
{
    if (op != SEL4_RPC_OP_COMPUTE || iterations > (UINT64_C(1) << 20)) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    uint64_t x = UINT64_C(0x243f6a8885a308d3);
    for (uint64_t i = 0; i < iterations; i++) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
    }
    reply->length = 1;
    reply->words[0] = x;
    return PROTECTED_RPC_OK;
}

protected_rpc_status_t sel4_rpc_bounded_search_service(
    const protected_rpc_call_context_t *context,
    const protected_rpc_message_t *request,
    protected_rpc_message_t *reply,
    void *cookie)
{
    if (context == NULL) {
        return PROTECTED_RPC_DENIED;
    }
    if (cookie != NULL) {
        const uint64_t *allowed = cookie;
        const uint64_t badge = protected_rpc_caller_badge(context);
        if (badge != allowed[0] && (allowed[1] == 0 || badge != allowed[1])) {
            return PROTECTED_RPC_DENIED;
        }
    }
#ifdef SEL4_RPC_FAULT_INJECTION
    if (request != NULL && request->length == 4
        && request->words[3] == SEL4_RPC_FAULT_NEEDLE) {
        __asm__ volatile(".word 0" : : : "memory");
    }
    if (request != NULL && request->length == 4
        && request->words[3] == SEL4_RPC_FAULT_OUTSIDE_USER_NEEDLE) {
        /* Diagnostic fault PCs are not entry addresses. Jump into the
         * negative Sv39 half to require an instruction fault outside the
         * admitted positive-user range, then authenticated kernel cleanup. */
        const uintptr_t target = UINT64_C(0xffffffc000000000);
        __asm__ volatile("jalr zero, 0(%0)" : : "r"(target) : "memory");
    }
#endif
    if (request != NULL && request->length == 1) {
        reply->length = 1;
        reply->words[0] = request->words[0] + 1;
        return PROTECTED_RPC_OK;
    }
    if (request != NULL && request->length == 2) {
        return sel4_rpc_kv_get(request->words[0], request->words[1], reply);
    }
    if (request != NULL && request->length == 3) {
        return sel4_rpc_compute(request->words[0], request->words[1], reply);
    }
    const uint64_t service_entry_cycles = search_read_cycles();
    protected_rpc_buffer_ref_t ref;
    protected_rpc_buffer_view_t view;
    if (request->length != 4
        || !protected_rpc_decode_buffer(request, 0, &ref)
        || request->words[3] > UINT8_MAX) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    protected_rpc_status_t status = protected_rpc_resolve_buffer(
        context, ref, PROTECTED_RPC_ACCESS_READ, &view);
    if (status != PROTECTED_RPC_OK) {
        return status;
    }

    const unsigned char *bytes = view.data;
    const unsigned char *match = memchr(
        bytes, (int)request->words[3], (size_t)view.length);
    const unsigned char *terminator = memchr(bytes, 0, (size_t)view.length);
    reply->length = 4;
    reply->words[0] = match == NULL ? view.length
                                    : (uint64_t)(match - bytes);
    reply->words[1] = terminator == NULL ? view.length
                                         : (uint64_t)(terminator - bytes);
    reply->words[2] = service_entry_cycles;
    reply->words[3] = search_read_cycles();
    return PROTECTED_RPC_OK;
}
