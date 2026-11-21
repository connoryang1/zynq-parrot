/* A separate userspace process owns the persistent lwIP instance. */
#include <stdint.h>
#include <stdlib.h>
#include <sel4/config.h>
#include <sel4/sel4.h>
#include "protected_rpc.h"
#include "protected_rpc_runtime.h"
#ifdef CONFIG_PLAT_BLACKPARROT
#include "protected_rpc_blackparrot.h"
#endif
#include "sel4_rpc_network_service.h"
#include "workload.h"

static protected_rpc_region_binding_t region;
static protected_rpc_server_config_t server_config;

static uint64_t stack_cycles(void)
{
    uint64_t value;
#ifdef CONFIG_PLAT_BLACKPARROT
    __asm__ volatile("csrr %0, 0xcc0" : "=r"(value) : : "memory");
#else
    __asm__ volatile("rdcycle %0" : "=r"(value) : : "memory");
#endif
    return value;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    const seL4_CPtr endpoint = strtoull(argv[0], NULL, 0);
    const seL4_CPtr control = strtoull(argv[1], NULL, 0);
    void *page = (void *)(uintptr_t)strtoull(argv[2], NULL, 0);
    if (endpoint == 0 || control == 0 || page == NULL) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    region = (protected_rpc_region_binding_t) {
        .region = {.opaque = NETWORK_REGION}, .local_base = page,
        .size = NETWORK_PAGE_BYTES,
        .access = PROTECTED_RPC_ACCESS_READ | PROTECTED_RPC_ACCESS_WRITE,
    };
    server_config = (protected_rpc_server_config_t) {
        .handler = sel4_rpc_network_service, .regions = &region,
        .region_count = 1, .max_requests = NETWORK_SOFTWARE_CALLS,
    };
    const uint64_t init_start = stack_cycles();
    const int initialized = bp_lwip_udp_init();
    const uint64_t init_cycles = stack_cycles() - init_start;
#ifdef CONFIG_PLAT_BLACKPARROT
    protected_rpc_blackparrot_server_runtime_t fixed, thread;
    if (initialized != 0
        || protected_rpc_blackparrot_server_prepare(&server_config, &fixed)
               != PROTECTED_RPC_OK
        || protected_rpc_blackparrot_server_prepare_thread(&server_config,
                                                          &thread)
               != PROTECTED_RPC_OK) {
        seL4_Send(control, seL4_MessageInfo_new(1, 0, 0, 0));
        return PROTECTED_RPC_BACKEND_ERROR;
    }
    seL4_SetMR(0, fixed.server_entry);
    seL4_SetMR(1, fixed.server_gp);
    seL4_SetMR(2, fixed.server_tp);
    seL4_SetMR(3, thread.server_entry);
    seL4_SetMR(4, init_cycles);
    seL4_Send(control, seL4_MessageInfo_new(0, 0, 0, 5));
#else
    seL4_SetMR(0, init_cycles);
    seL4_Send(control, seL4_MessageInfo_new(initialized != 0, 0, 0, 1));
    if (initialized != 0) {
        return PROTECTED_RPC_BACKEND_ERROR;
    }
#endif
    protected_rpc_status_t status = protected_rpc_serve(
        (protected_rpc_endpoint_t){.opaque = endpoint}, &server_config);
    const uint64_t close_start = stack_cycles();
    bp_lwip_udp_close();
    const uint64_t close_cycles = stack_cycles() - close_start;
    seL4_SetMR(0, close_cycles);
    seL4_Send(control, seL4_MessageInfo_new(status, 0, 0, 1));
    for (;;) {
        seL4_Yield();
    }
}
