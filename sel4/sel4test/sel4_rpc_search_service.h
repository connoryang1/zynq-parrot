#ifndef SEL4_RPC_SEARCH_SERVICE_H
#define SEL4_RPC_SEARCH_SERVICE_H

#include "protected_rpc.h"

#define SEL4_RPC_SEARCH_BYTES 1024u
#define SEL4_RPC_SEARCH_NEEDLE 'z'
#define SEL4_RPC_SEARCH_CALLER_BADGE UINT64_C(0x5e1a)
#define SEL4_RPC_FAULT_NEEDLE UINT64_C(0xfe)
#define SEL4_RPC_FAULT_OUTSIDE_USER_NEEDLE UINT64_C(0xfd)
#ifdef SEL4_RPC_SMOKE
#define SEL4_RPC_SEARCH_WARMUP_CALLS 0u
#define SEL4_RPC_SEARCH_MEASURED_CALLS 2u
#define SEL4_RPC_SEARCH_DISTRIBUTION_CALLS 1u
#define SEL4_RPC_SEARCH_L1D_COLD_CALLS 1u
#define SEL4_RPC_SEARCH_HIERARCHY_COLD_CALLS 1u
#define SEL4_RPC_SEARCH_FALLBACK_CALLS 1u
#else
#define SEL4_RPC_SEARCH_WARMUP_CALLS 8u
#define SEL4_RPC_SEARCH_MEASURED_CALLS 256u
#define SEL4_RPC_SEARCH_DISTRIBUTION_CALLS 64u
#define SEL4_RPC_SEARCH_L1D_COLD_CALLS 64u
#define SEL4_RPC_SEARCH_HIERARCHY_COLD_CALLS 64u
#define SEL4_RPC_SEARCH_FALLBACK_CALLS 8u
#endif
#ifdef SEL4_RPC_SMOKE
#define SEL4_RPC_NULL_CALLS 1u
#else
#define SEL4_RPC_NULL_CALLS 64u
#endif
/* Workload sweep: null, KV GET, and compute kernels of increasing size. */
#define SEL4_RPC_SECOND_CLIENT_MAGIC UINT64_C(0xc11e47)
#define SEL4_RPC_OP_KV_GET UINT64_C(1)
#define SEL4_RPC_OP_COMPUTE UINT64_C(2)
/* Two-word request like KV GET, served by a server-private B+tree index. */
#define SEL4_RPC_OP_BTREE_GET UINT64_C(3)
#define SEL4_RPC_SWEEP_WORKLOADS 8u
/* Multi-get application: each text request names 1..8 keys (every block of
 * eight requests names 36), parsed and answered by the client around one
 * B+tree lookup per key. The lookup count is fixed so the counted software
 * server can serve the IPC run. */
#define SEL4_RPC_KVAPP_WARMUP 8u
#define SEL4_RPC_KVAPP_MEASURED 64u
#define SEL4_RPC_KVAPP_REQUESTS (SEL4_RPC_KVAPP_WARMUP + SEL4_RPC_KVAPP_MEASURED)
#define SEL4_RPC_KVAPP_MAX_KEYS 8u
#define SEL4_RPC_KVAPP_LOOKUPS (SEL4_RPC_KVAPP_REQUESTS / 8u * 36u)

#define SEL4_RPC_KVAPP_BATCH_PASSES 4u

static inline unsigned sel4_rpc_kvapp_batch_limit(unsigned pass)
{
    return pass == 1 || pass == 2 ? 4u : SEL4_RPC_KVAPP_MAX_KEYS;
}

static inline unsigned sel4_rpc_kvapp_key_count(unsigned request)
{
    return 1u + (request * 5u) % SEL4_RPC_KVAPP_MAX_KEYS;
}

#if defined(CONFIG_PLAT_BLACKPARROT) && !defined(SEL4_RPC_FAULT_INJECTION)
/* One untimed ordinary service operation checks expiry of a live hardware
 * lease. It is outside every benchmark loop and absent from QEMU/fault runs. */
#define SEL4_RPC_SEARCH_SCHEDULING_SOFTWARE_REQUESTS 1u
#else
#define SEL4_RPC_SEARCH_SCHEDULING_SOFTWARE_REQUESTS 0u
#endif
#ifdef SEL4_RPC_FAULT_INJECTION
#define SEL4_RPC_SEARCH_NOTIFICATION_REQUESTS 0u
#define SEL4_RPC_SEARCH_SOFTWARE_REQUESTS 0u
#else
#define SEL4_RPC_SEARCH_NOTIFICATION_REQUESTS \
    (SEL4_RPC_SEARCH_WARMUP_CALLS + SEL4_RPC_SEARCH_MEASURED_CALLS \
     + SEL4_RPC_SEARCH_DISTRIBUTION_CALLS \
     + SEL4_RPC_SEARCH_L1D_COLD_CALLS \
     + SEL4_RPC_SEARCH_HIERARCHY_COLD_CALLS)
#define SEL4_RPC_SEARCH_SOFTWARE_REQUESTS \
    (SEL4_RPC_SEARCH_WARMUP_CALLS + SEL4_RPC_SEARCH_MEASURED_CALLS \
     + SEL4_RPC_SEARCH_DISTRIBUTION_CALLS \
     + SEL4_RPC_SEARCH_L1D_COLD_CALLS \
     + SEL4_RPC_SEARCH_HIERARCHY_COLD_CALLS \
     + SEL4_RPC_SEARCH_FALLBACK_CALLS \
     + SEL4_RPC_SEARCH_SCHEDULING_SOFTWARE_REQUESTS \
     + SEL4_RPC_SWEEP_WORKLOADS \
       * (SEL4_RPC_SEARCH_WARMUP_CALLS + SEL4_RPC_NULL_CALLS) \
     + SEL4_RPC_KVAPP_LOOKUPS)
#endif

/* Notifications carry only a badge, so the comparison transport uses this
 * explicitly shared request/reply mailbox. It is a baseline, not the protected
 * RPC ABI: both processes can modify it and sequence numbers provide only
 * protocol integrity, not authority. */
typedef struct {
    uint64_t request_sequence;
    uint64_t request_length;
    uint64_t request_words[PROTECTED_RPC_MAX_WORDS];
    uint64_t reply_sequence;
    uint64_t reply_length;
    uint64_t reply_words[PROTECTED_RPC_MAX_WORDS];
    uint64_t status;
} sel4_rpc_notification_mailbox_t;

uint64_t sel4_rpc_kv_key(uint64_t index);
protected_rpc_status_t sel4_rpc_kv_get(uint64_t op, uint64_t key,
                                       protected_rpc_message_t *reply);
protected_rpc_status_t sel4_rpc_compute(uint64_t op, uint64_t iterations,
                                        protected_rpc_message_t *reply);

typedef int (*sel4_rpc_kvapp_lookup_t)(void *ctx, uint64_t key,
                                       uint64_t *value);
typedef int (*sel4_rpc_batch_lookup_t)(void *, unsigned, const uint64_t *, uint64_t *);
typedef struct {
    uint64_t checksum;
    uint64_t lookups;
    uint64_t failures;
    uint64_t total_cycles;
} sel4_rpc_kvapp_result_t;
/* Runs all requests; per-request cycles for the measured ones go to
 * cycles[0..SEL4_RPC_KVAPP_MEASURED). */
void sel4_rpc_kvapp_run(sel4_rpc_kvapp_lookup_t lookup, sel4_rpc_batch_lookup_t batch, void *ctx,
                        uint64_t (*clock)(void), uint64_t *cycles,
                        sel4_rpc_kvapp_result_t *out);

protected_rpc_status_t sel4_rpc_bounded_search_service(
    const protected_rpc_call_context_t *context,
    const protected_rpc_message_t *request,
    protected_rpc_message_t *reply,
    void *cookie);

#endif
