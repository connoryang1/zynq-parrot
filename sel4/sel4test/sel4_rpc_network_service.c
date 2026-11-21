/* Run the same real lwIP packet operation behind every RPC transport. */
#include <stdint.h>
#ifndef BP_NETWORK_FREESTANDING
#include <sel4/config.h>
#endif
#include "sel4_rpc_network_service.h"
#include "workload.h"

static uint64_t network_operations;

static uint64_t network_cycles(void)
{
    uint64_t value;
#ifdef CONFIG_PLAT_BLACKPARROT
    __asm__ volatile("csrr %0, 0xcc0" : "=r"(value) : : "memory");
#else
    __asm__ volatile("rdcycle %0" : "=r"(value) : : "memory");
#endif
    return value;
}

protected_rpc_status_t sel4_rpc_network_service(
    const protected_rpc_call_context_t *context,
    const protected_rpc_message_t *request,
    protected_rpc_message_t *reply, void *cookie)
{
    (void)cookie;
    const uint64_t entry = network_cycles();
    if (context == NULL || protected_rpc_caller_badge(context) != NETWORK_BADGE
        || request == NULL || request->length != 4) {
        return PROTECTED_RPC_DENIED;
    }
    protected_rpc_buffer_ref_t ref;
    protected_rpc_buffer_view_t view;
    if (!protected_rpc_decode_buffer(request, 0, &ref)
        || request->words[3] < 28 || request->words[3] > 1428) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    protected_rpc_status_t status = protected_rpc_resolve_buffer(
        context, ref, PROTECTED_RPC_ACCESS_READ | PROTECTED_RPC_ACCESS_WRITE,
        &view);
    if (status != PROTECTED_RPC_OK) {
        return status;
    }
    if (view.length != NETWORK_PAGE_BYTES) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    unsigned char *page = view.data;
    size_t output_length = 0;
    if (bp_lwip_udp_process(page, (size_t)request->words[3],
                            page + NETWORK_OUTPUT_OFFSET,
                            NETWORK_OUTPUT_CAPACITY, &output_length) != 0) {
        return PROTECTED_RPC_BACKEND_ERROR;
    }
    reply->length = 4;
    reply->words[0] = output_length;
    reply->words[1] = ++network_operations;
    reply->words[2] = entry;
    reply->words[3] = network_cycles();
    return PROTECTED_RPC_OK;
}
