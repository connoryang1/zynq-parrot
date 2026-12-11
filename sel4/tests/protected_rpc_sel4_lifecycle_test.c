/* Check seL4 binding recovery through the real route/backend implementation. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <sel4/sel4.h>
#include "blackparrot_rpc_abi.h"
#include "protected_rpc_backend.h"
#include "protected_rpc_blackparrot.h"

seL4_Word mock_sel4_mrs[16];
seL4_CPtr mock_sel4_caps[4];
static uint64_t generation, installed_token;
static unsigned service_effects, software_effects;
static bool deny_bind, fail_service;

seL4_MessageInfo_t seL4_Call(seL4_CPtr endpoint, seL4_MessageInfo_t info)
{
    (void)endpoint;
    seL4_Word error = seL4_NoError;
    if (seL4_MessageInfo_get_label(info) == BP_RPC_SEL4_BIND_LABEL) {
        if (deny_bind || installed_token != 0) {
            error = seL4_DeleteFirst;
        } else {
            installed_token = ++generation;
            mock_sel4_mrs[0] = installed_token;
        }
    } else {
        assert(seL4_MessageInfo_get_label(info) == BP_RPC_SEL4_UNBIND_LABEL);
        if (installed_token == 0) {
            error = seL4_IllegalOperation;
        } else {
            installed_token = 0;
        }
    }
    return seL4_MessageInfo_new(error, 0, 0, error == seL4_NoError);
}

uint64_t protected_rpc_blackparrot_arch_call(
    uint64_t token, uint64_t words[BP_RPC_MAX_WORDS], uint64_t request_meta,
    uint64_t *reply_meta)
{
    assert(bp_rpc_request_meta_valid(request_meta));
    if (token != installed_token) {
        *reply_meta = 0;
        return BP_RPC_OUTCOME_REVOKED;
    }
    service_effects++;
    if (fail_service) {
        *reply_meta = BP_RPC_FAILURE_SERVER_FAULT;
        return BP_RPC_OUTCOME_COMMITTED_FAILED;
    }
    words[0] = service_effects;
    *reply_meta = bp_rpc_reply_meta(1, PROTECTED_RPC_OK);
    return BP_RPC_OUTCOME_COMPLETED;
}

static protected_rpc_status_t software_call(protected_rpc_endpoint_t endpoint,
    const protected_rpc_message_t *request, protected_rpc_attempt_result_t *result)
{
    (void)endpoint;
    (void)request;
    software_effects++;
    result->disposition = PROTECTED_RPC_ATTEMPT_COMPLETED;
    result->status = PROTECTED_RPC_OK;
    result->path = PROTECTED_RPC_PATH_SOFTWARE;
    return PROTECTED_RPC_OK;
}
const protected_rpc_backend_t protected_rpc_software_backend = {software_call};

int main(void)
{
    const protected_rpc_endpoint_t endpoint = {.opaque = 7}, other = {.opaque = 8};
    const protected_rpc_blackparrot_binding_t binding = {
        .server_tcb = 9, .server_entry = 0x10000, .server_sp = 0x20000,
        .request_words = 1, .reply_words = 1,
    };
    const protected_rpc_message_t request = {.length = 1, .words = {42}};
    const protected_rpc_call_options_t auto_route = {.route = PROTECTED_RPC_ROUTE_AUTO};
    const protected_rpc_call_options_t hardware = {.route = PROTECTED_RPC_ROUTE_HARDWARE};
    protected_rpc_call_result_t result;

    assert(protected_rpc_blackparrot_bind(endpoint, &binding) == PROTECTED_RPC_OK);
    fail_service = true;
    assert(protected_rpc_call(endpoint, &request, &auto_route, &result)
           == PROTECTED_RPC_SERVER_FAULT);
    assert(service_effects == 1 && software_effects == 0 && result.reply.length == 0);
    /* Model kernel cleanup on switch-away after the committed failure. */
    installed_token = 0;
    assert(protected_rpc_blackparrot_unbind(endpoint) == PROTECTED_RPC_DENIED);
    assert(protected_rpc_call(endpoint, &request, &hardware, &result)
           == PROTECTED_RPC_REVOKED);
    assert(service_effects == 1 && software_effects == 0);
    deny_bind = true;
    assert(protected_rpc_blackparrot_bind(endpoint, &binding) == PROTECTED_RPC_DENIED);
    assert(protected_rpc_call(endpoint, &request, &hardware, &result)
           == PROTECTED_RPC_REVOKED);
    assert(service_effects == 1 && software_effects == 0);
    deny_bind = false;
    assert(protected_rpc_blackparrot_bind(endpoint, &binding) == PROTECTED_RPC_OK);
    fail_service = false;
    assert(protected_rpc_call(endpoint, &request, &hardware, &result) == PROTECTED_RPC_OK);
    assert(service_effects == 2 && software_effects == 0);

    /* A live local association also becomes replaceable after authoritative
     * kernel cleanup, without requiring a sacrificial stale-token call. */
    installed_token = 0;
    assert(protected_rpc_blackparrot_bind(endpoint, &binding) == PROTECTED_RPC_OK);
    assert(protected_rpc_call(endpoint, &request, &hardware, &result) == PROTECTED_RPC_OK);
    assert(service_effects == 3);

    /* Kernel authority for a different endpoint cannot erase the old local
     * terminal marker: failed attach rolls back only the new kernel slot. */
    fail_service = true;
    assert(protected_rpc_call(endpoint, &request, &auto_route, &result)
           == PROTECTED_RPC_SERVER_FAULT);
    installed_token = 0;
    assert(protected_rpc_blackparrot_bind(other, &binding) == PROTECTED_RPC_DENIED);
    assert(installed_token == 0);
    assert(protected_rpc_call(endpoint, &request, &hardware, &result)
           == PROTECTED_RPC_REVOKED);
    assert(service_effects == 4 && software_effects == 0);
    assert(protected_rpc_blackparrot_bind(endpoint, &binding) == PROTECTED_RPC_OK);
    assert(protected_rpc_blackparrot_unbind(endpoint) == PROTECTED_RPC_OK);

    /* Uncommitted lease expiry remains precisely fallback-safe. */
    assert(protected_rpc_blackparrot_bind(endpoint, &binding) == PROTECTED_RPC_OK);
    installed_token = 0;
    assert(protected_rpc_call(endpoint, &request, &auto_route, &result) == PROTECTED_RPC_OK);
    assert(result.path == PROTECTED_RPC_PATH_SOFTWARE);
    assert(service_effects == 4 && software_effects == 1);
    puts("seL4 lease/fault cleanup, fresh authority, and exactly-once fallback: PASS");
    return 0;
}
