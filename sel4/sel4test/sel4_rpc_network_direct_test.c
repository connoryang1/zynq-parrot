/* Matched direct/IPC/protected real-stack operations; no RPC work charged to direct. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sel4/sel4.h>
#include <sel4utils/process.h>
#include <vka/capops.h>
#include <vka/object.h>
#include <vspace/vspace.h>
#include "protected_rpc.h"
#ifdef CONFIG_PLAT_BLACKPARROT
#include "protected_rpc_blackparrot.h"
#endif
#include "sel4_rpc_network_service.h"
#include "workload.h"
#include "../helpers.h"

static uint64_t cycles(void)
{
    uint64_t result;
#ifdef CONFIG_PLAT_BLACKPARROT
    __asm__ volatile("csrr %0, 0xcc0" : "=r"(result) : : "memory");
#else
    __asm__ volatile("rdcycle %0" : "=r"(result) : : "memory");
#endif
    return result;
}

typedef struct {
    uint64_t total, build, pre, stack, post, verify;
} network_sample_t;

static int test_network_direct_reference(env_t env)
{
    const uint64_t setup_start = cycles();
    sel4utils_process_t server = {0};
    vka_object_t control = {0}, endpoint = {0};
    void *page = NULL, *shadow = NULL, *remote_page = NULL;
    cspacepath_t endpoint_path = {0}, caller_cap = {0}, control_path = {0};
    int caller_slot = 0, configured = 0, direct_initialized = 0;
    int server_finished = 0;
    uint64_t direct_init_cycles = 0, direct_close_cycles = 0;
    uint64_t server_init_cycles = 0, server_close_cycles = 0;
    int error = vka_alloc_endpoint(&env->vka, &endpoint);
    test_eq(error, 0);
    if (error != 0) goto cleanup;
    error = vka_alloc_endpoint(&env->vka, &control);
    test_eq(error, 0);
    if (error != 0) goto cleanup;
    sel4utils_process_config_t config = process_config_default_simple(
        &env->simple, "sel4-rpc-server", OUR_PRIO);
    config = process_config_asid_pool(config, env->asid_pool);
    config = process_config_create_cnode(config, 10);
    vka_object_t fault_endpoint = {.cptr = env->endpoint};
    config = process_config_fault_endpoint(config, fault_endpoint);
    error = sel4utils_configure_process_custom(
        &server, &env->vka, &env->vspace, config);
    test_eq(error, 0);
    if (error != 0) goto cleanup;
    configured = 1;
    page = vspace_new_pages(&env->vspace, seL4_AllRights, 1, seL4_PageBits);
    test_assert(page != NULL);
    if (page == NULL) goto cleanup;
    memset(page, 0, NETWORK_PAGE_BYTES);
    remote_page = vspace_share_mem(
        &env->vspace, &server.vspace, page, 1, seL4_PageBits,
        seL4_CapRights_new(false, false, true, true), true);
    test_assert(remote_page != NULL);
    if (remote_page == NULL) goto cleanup;
#ifdef CONFIG_PLAT_BLACKPARROT
    shadow = vspace_new_pages(&server.vspace, seL4_AllRights, 4, seL4_PageBits);
    test_assert(shadow != NULL);
    if (shadow == NULL) goto cleanup;
#endif
    vka_cspace_make_path(&env->vka, endpoint.cptr, &endpoint_path);
    vka_cspace_make_path(&env->vka, control.cptr, &control_path);
    const seL4_CPtr remote_endpoint =
        sel4utils_copy_path_to_process(&server, endpoint_path);
    const seL4_CPtr remote_control =
        sel4utils_copy_path_to_process(&server, control_path);
    test_assert(remote_endpoint != (seL4_CPtr)-1);
    test_assert(remote_control != (seL4_CPtr)-1);
    if (remote_endpoint == (seL4_CPtr)-1 || remote_control == (seL4_CPtr)-1)
        goto cleanup;
    error = vka_cspace_alloc_path(&env->vka, &caller_cap);
    test_eq(error, 0);
    if (error != 0) goto cleanup;
    caller_slot = 1;
    error = vka_cnode_mint(&caller_cap, &endpoint_path, seL4_AllRights,
                          NETWORK_BADGE);
    test_eq(error, 0);
    if (error != 0) goto cleanup;
    char strings[3][WORD_STRING_SIZE];
    char *args[3];
    sel4utils_create_word_args(strings, args, 3, remote_endpoint,
                               remote_control, (seL4_Word)remote_page);
    error = sel4utils_spawn_process_v(&server, &env->vka, &env->vspace,
                                      3, args, 1);
    test_eq(error, 0);
    if (error != 0) goto cleanup;
    seL4_MessageInfo_t ready = seL4_Recv(control.cptr, NULL);
    test_eq(seL4_MessageInfo_get_label(ready), 0);
    if (seL4_MessageInfo_get_label(ready) != 0) goto cleanup;
#ifdef CONFIG_PLAT_BLACKPARROT
    test_eq(seL4_MessageInfo_get_length(ready), 5);
    protected_rpc_blackparrot_binding_t fixed = {
        .server_tcb = server.thread.tcb.cptr,
        .server_entry = seL4_GetMR(0),
        .server_sp = (uintptr_t)shadow + 4 * BIT(seL4_PageBits),
        .server_gp = seL4_GetMR(1), .server_tp = seL4_GetMR(2),
        .request_words = 4, .reply_words = 4,
        .region = {
            .region = {.opaque = NETWORK_REGION},
            .caller_base = (uintptr_t)page,
            .server_base = (uintptr_t)remote_page,
            .size = NETWORK_PAGE_BYTES,
            .access = PROTECTED_RPC_ACCESS_READ | PROTECTED_RPC_ACCESS_WRITE,
        },
    };
    const seL4_Word thread_entry = seL4_GetMR(3);
    server_init_cycles = seL4_GetMR(4);
    test_assert(fixed.server_entry != 0 && thread_entry != 0);
    if (seL4_MessageInfo_get_length(ready) != 5
        || fixed.server_entry == 0 || thread_entry == 0) goto cleanup;
    /* A Send-ready receiver can still be runnable; let it block in Recv. */
#else
    test_eq(seL4_MessageInfo_get_length(ready), 1);
    if (seL4_MessageInfo_get_length(ready) != 1) goto cleanup;
    server_init_cycles = seL4_GetMR(0);
#endif
    seL4_Yield();
    const uint64_t setup_cycles = cycles() - setup_start;
    const protected_rpc_endpoint_t rpc = {.opaque = caller_cap.capPtr};
    const uint64_t init_start = cycles();
    const int initialized = bp_lwip_udp_init();
    direct_init_cycles = cycles() - init_start;
    test_eq(initialized, 0);
    if (initialized != 0) goto cleanup;
    direct_initialized = 1;
    const size_t payloads[NETWORK_CASES] = {64, 512, 1400};
#ifdef CONFIG_PLAT_BLACKPARROT
    const unsigned modes[] = {3, 0, 3, 1, 1, 3, 0, 3};
    const uint64_t expected_server_operations = 4 * NETWORK_CASES * NETWORK_CALLS;
#else
    const unsigned modes[] = {3, 0, 0, 3};
    const uint64_t expected_server_operations = 2 * NETWORK_CASES * NETWORK_CALLS;
#endif
    const char *names[] = {"ipc", "fixed", "unused", "direct"};
    uint64_t operations = 0, server_operations = 0, direct_operations = 0;
    uint16_t output_ids[2] = {0, 0};
    uint16_t first_ids[2] = {0, 0};
    int have_ids[2] = {0, 0};
    for (unsigned size_case = 0; size_case < NETWORK_CASES; size_case++) {
        for (unsigned slot = 0; slot < sizeof(modes) / sizeof(modes[0]); slot++) {
            const unsigned mode = modes[slot];
            uint64_t bind_cycles = 0, unbind_cycles = 0;
#ifdef CONFIG_PLAT_BLACKPARROT
            if (mode == 1) {
                protected_rpc_blackparrot_binding_t binding = fixed;
                const uint64_t bind_start = cycles();
                const protected_rpc_status_t status =
                    protected_rpc_blackparrot_bind(rpc, &binding);
                bind_cycles = cycles() - bind_start;
                test_eq(status, PROTECTED_RPC_OK);
                if (status != PROTECTED_RPC_OK) goto cleanup;
            }
#endif
            const protected_rpc_call_options_t options = {
                .route = mode == 0 ? PROTECTED_RPC_ROUTE_SOFTWARE
                                   : PROTECTED_RPC_ROUTE_HARDWARE,
            };
            network_sample_t samples[NETWORK_CALLS];
            for (unsigned sample = 0; sample < NETWORK_CALLS; sample++) {
                const uint64_t begin = cycles();
                size_t input_length = 0;
                /* Identical request bytes for every path and mirrored batch. */
                const uint32_t this_sequence = (size_case + 1) * 1000 + sample + 1;
                const int built = bp_lwip_udp_build_request(
                    page, NETWORK_OUTPUT_OFFSET, payloads[size_case],
                    this_sequence, &input_length);
                const uint64_t call_start = cycles();
                size_t reply_length = 0;
                uint64_t service_entry = 0, service_exit = 0;
                int processed = 0;
                if (mode == 3) {
                    service_entry = cycles();
                    const int status = bp_lwip_udp_process(
                        page, input_length,
                        (unsigned char *)page + NETWORK_OUTPUT_OFFSET,
                        NETWORK_OUTPUT_CAPACITY, &reply_length);
                    service_exit = cycles();
                    processed = status == 0;
                } else {
                    protected_rpc_message_t request = {0};
                    const protected_rpc_buffer_ref_t ref = {
                        .region = {.opaque = NETWORK_REGION}, .offset = 0,
                        .length = NETWORK_PAGE_BYTES,
                    };
                    const int encoded = protected_rpc_encode_buffer(&request, 0, ref);
                    request.length = 4;
                    request.words[3] = input_length;
                    protected_rpc_call_result_t result;
                    const protected_rpc_status_t status =
                        protected_rpc_call(rpc, &request, &options, &result);
                    service_entry = result.reply.words[2];
                    service_exit = result.reply.words[3];
                    reply_length = (size_t)result.reply.words[0];
                    processed = encoded && status == PROTECTED_RPC_OK
                        && result.reply.length == 4
                        && result.path == (mode == 0 ? PROTECTED_RPC_PATH_SOFTWARE
                                                    : PROTECTED_RPC_PATH_HARDWARE)
                        && result.reply.words[1] == server_operations + 1;
                }
                const uint64_t call_end = cycles();
                uint16_t ip_id = 0;
                const int verified = processed
                    && reply_length <= NETWORK_OUTPUT_CAPACITY
                    && bp_lwip_udp_verify_reply(
                        page, input_length,
                        (unsigned char *)page + NETWORK_OUTPUT_OFFSET,
                        reply_length, &ip_id) == 0;
                const uint64_t end = cycles();
                const int valid_times = call_start <= service_entry
                    && service_entry < service_exit && service_exit <= call_end;
                const unsigned stack_owner = mode == 3 ? 0 : 1;
                const int valid_id = !have_ids[stack_owner]
                    || ip_id == (uint16_t)(output_ids[stack_owner] + 1);
                const int matching_initial_id = have_ids[stack_owner]
                    || !have_ids[1 - stack_owner]
                    || ip_id == first_ids[1 - stack_owner];
                const int correct = built == 0 && verified && valid_times
                    && valid_id && matching_initial_id;
                test_assert(correct);
                if (!correct) {
#ifdef CONFIG_PLAT_BLACKPARROT
                    if (mode == 1) (void)protected_rpc_blackparrot_unbind(rpc);
#endif
                    goto cleanup;
                }
                if (!have_ids[stack_owner]) first_ids[stack_owner] = ip_id;
                output_ids[stack_owner] = ip_id;
                have_ids[stack_owner] = 1;
                operations++;
                if (mode == 3) direct_operations++;
                else server_operations++;
                samples[sample] = (network_sample_t) {
                    .total = end - begin, .build = call_start - begin,
                    .pre = service_entry - call_start,
                    .stack = service_exit - service_entry,
                    .post = call_end - service_exit,
                    .verify = end - call_end,
                };
            }
#ifdef CONFIG_PLAT_BLACKPARROT
            if (mode == 1) {
                const uint64_t unbind_start = cycles();
                const protected_rpc_status_t status =
                    protected_rpc_blackparrot_unbind(rpc);
                unbind_cycles = cycles() - unbind_start;
                test_eq(status, PROTECTED_RPC_OK);
                if (status != PROTECTED_RPC_OK) goto cleanup;
            }
#endif
            printf("SEL4_NETWORK_DIRECT_RAW payload=%zu slot=%u mode=%s calls=%u "
                   "bind_cycles=%" PRIu64 " unbind_cycles=%" PRIu64 " samples=",
                   payloads[size_case], slot, names[mode], NETWORK_CALLS,
                   bind_cycles, unbind_cycles);
            for (unsigned sample = 0; sample < NETWORK_CALLS; sample++) {
                network_sample_t *s = &samples[sample];
                printf("%s%" PRIu64 ":%" PRIu64 ":%" PRIu64 ":%" PRIu64
                       ":%" PRIu64 ":%" PRIu64, sample ? "," : "",
                       s->total, s->build, s->pre, s->stack, s->post, s->verify);
            }
            printf("\n");
            if (mode == 0 && server_operations == expected_server_operations) {
                /* Finish server close outside all operation intervals before
                 * the final direct phase; no runnable close tail competes. */
                ready = seL4_Recv(control.cptr, NULL);
                test_eq(seL4_MessageInfo_get_label(ready), PROTECTED_RPC_OK);
                test_eq(seL4_MessageInfo_get_length(ready), 1);
                if (seL4_MessageInfo_get_label(ready) != PROTECTED_RPC_OK
                    || seL4_MessageInfo_get_length(ready) != 1) goto cleanup;
                server_close_cycles = seL4_GetMR(0);
                error = seL4_TCB_Suspend(server.thread.tcb.cptr);
                test_eq(error, 0);
                if (error != 0) goto cleanup;
                server_finished = 1;
            }
        }
    }
    test_assert(server_finished);
    if (!server_finished) goto cleanup;
    printf("SEL4_NETWORK_DIRECT_COMPLETE stack=lwip-2.2.1 protocol=ipv4-udp-echo "
           "interface=memory payloads=64,512,1400 operations=%" PRIu64
           " direct_operations=%" PRIu64 " server_operations=%" PRIu64
           " checksums=verified payload=verified input=matched "
           "first=retained lifecycle=separate setup_cycles=%" PRIu64 "\n",
           operations, direct_operations, server_operations, setup_cycles);
cleanup:;
    if (direct_initialized) {
        const uint64_t close_start = cycles();
        bp_lwip_udp_close();
        direct_close_cycles = cycles() - close_start;
    }
    const uint64_t cleanup_start = cycles();
    if (configured) {
        (void)seL4_TCB_Suspend(server.thread.tcb.cptr);
        if (shadow != NULL)
            vspace_unmap_pages(&server.vspace, shadow, 4, seL4_PageBits, VSPACE_FREE);
        server.fault_endpoint.cptr = 0;
        sel4utils_destroy_process(&server, &env->vka);
    }
    if (page != NULL)
        vspace_unmap_pages(&env->vspace, page, 1, seL4_PageBits, VSPACE_FREE);
    if (caller_slot) {
        (void)vka_cnode_delete(&caller_cap);
        vka_cspace_free(&env->vka, caller_cap.capPtr);
    }
    if (control.cptr != 0) vka_free_object(&env->vka, &control);
    if (endpoint.cptr != 0) vka_free_object(&env->vka, &endpoint);
    const uint64_t cleanup_cycles = cycles() - cleanup_start;
    printf("SEL4_NETWORK_DIRECT_LIFECYCLE direct_init_cycles=%" PRIu64
           " direct_close_cycles=%" PRIu64 " server_init_cycles=%" PRIu64
           " server_close_cycles=%" PRIu64 "\n", direct_init_cycles,
           direct_close_cycles, server_init_cycles, server_close_cycles);
    printf("SEL4_NETWORK_DIRECT_CLEANUP cycles=%" PRIu64 " process=destroyed\n",
           cleanup_cycles);
    return sel4test_get_result();
}

DEFINE_TEST(SEL4NETWORKDIRECT0001, "Direct reference for complete userspace UDP operations",
            test_network_direct_reference, !config_set(CONFIG_KERNEL_MCS))
