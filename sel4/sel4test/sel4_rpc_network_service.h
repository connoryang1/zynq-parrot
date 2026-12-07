#ifndef SEL4_RPC_NETWORK_SERVICE_H
#define SEL4_RPC_NETWORK_SERVICE_H

#include "protected_rpc.h"

#define NETWORK_REGION UINT64_C(0x4e455401)
#define NETWORK_BADGE UINT64_C(0x5e1a)
#define NETWORK_PAGE_BYTES 4096u
#define NETWORK_OUTPUT_OFFSET 2048u
#define NETWORK_OUTPUT_CAPACITY 1536u
#define NETWORK_CALLS 33u
#define NETWORK_CASES 3u
#define NETWORK_SOFTWARE_CALLS (2u * NETWORK_CASES * NETWORK_CALLS)

protected_rpc_status_t sel4_rpc_network_service(
    const protected_rpc_call_context_t *context,
    const protected_rpc_message_t *request,
    protected_rpc_message_t *reply, void *cookie);

#endif
