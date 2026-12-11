/* Minimal server image for the focused protected-RPC integration test. */

#include <stdint.h>
#include <stdlib.h>
#include <sel4/config.h>
#include <sel4/sel4.h>

#include "protected_rpc.h"
#include "protected_rpc_runtime.h"
#ifdef CONFIG_PLAT_BLACKPARROT
#include "protected_rpc_blackparrot.h"
#include "blackparrot_rpc_abi.h"
#endif
#include "sel4_rpc_search_service.h"

#define SERVER_SOFTWARE_CALLS SEL4_RPC_SEARCH_SOFTWARE_REQUESTS
#define SERVER_NOTIFICATION_CALLS SEL4_RPC_SEARCH_NOTIFICATION_REQUESTS

static protected_rpc_region_binding_t server_region;
static protected_rpc_server_config_t server_config;
/* Allowed caller badges: [0] the primary client, [1] an optional second
 * client (RETARGET builds), 0 when unused. */
static uint64_t server_expected_badge[2];

static protected_rpc_status_t serve_notifications(
    seL4_CPtr request_notification, seL4_CPtr reply_notification,
    volatile sel4_rpc_notification_mailbox_t *mailbox)
{
    for (uint64_t expected = 1; expected <= SERVER_NOTIFICATION_CALLS;
         expected++) {
        seL4_Wait(request_notification, NULL);
        const uint64_t sequence = __atomic_load_n(
            &mailbox->request_sequence, __ATOMIC_ACQUIRE);
        protected_rpc_message_t request = {0};
        protected_rpc_message_t reply;
        protected_rpc_status_t status = PROTECTED_RPC_BACKEND_ERROR;
        if (sequence == expected
            && mailbox->request_length <= PROTECTED_RPC_MAX_WORDS) {
            request.length = (uint8_t)mailbox->request_length;
            for (size_t word = 0; word < PROTECTED_RPC_MAX_WORDS; word++) {
                request.words[word] = mailbox->request_words[word];
            }
            status = protected_rpc_dispatch(
                &server_config, 0, &request, &reply);
        } else {
            reply = (protected_rpc_message_t) {0};
        }
        mailbox->reply_length = reply.length;
        for (size_t word = 0; word < PROTECTED_RPC_MAX_WORDS; word++) {
            mailbox->reply_words[word] = reply.words[word];
        }
        mailbox->status = status;
        __atomic_store_n(&mailbox->reply_sequence, expected, __ATOMIC_RELEASE);
        seL4_Signal(reply_notification);
    }
    return PROTECTED_RPC_OK;
}

#ifdef CONFIG_PLAT_BLACKPARROT
static _Thread_local volatile uint64_t library_counter;
static protected_rpc_blackparrot_library_entry_t library_entry;

static protected_rpc_status_t count_in_library_tls(
    const protected_rpc_call_context_t *context, const protected_rpc_message_t *request,
    protected_rpc_message_t *reply, void *cookie)
{
    (void)cookie;
    if (protected_rpc_caller_badge(context) != server_expected_badge[0] ||
        request->length != 1 || request->words[0] != 1) return PROTECTED_RPC_INVALID_ARGUMENT;
    reply->length = 1;
    reply->words[0] = ++library_counter;
    return PROTECTED_RPC_OK;
}
static const protected_rpc_server_config_t library_config = {.handler = count_in_library_tls};

/* Lean protected handler for the same operations as the sweep (null, KV GET,
 * compute): identical service code, no message structs or per-call config
 * validation; the badge check stays on every call. */
static uint64_t lean_handler(void *cookie, uint64_t badge, uint64_t meta,
                             uint64_t words[PROTECTED_RPC_MAX_WORDS])
{
    const uint64_t *allowed = cookie;
    if (badge != allowed[0] && (allowed[1] == 0 || badge != allowed[1])) {
        words[0] = words[1] = words[2] = words[3] = 0;
        return bp_rpc_reply_meta(0, PROTECTED_RPC_DENIED);
    }
    const uint64_t length = bp_rpc_request_length(meta);
    protected_rpc_message_t reply = {0};
    protected_rpc_status_t status = PROTECTED_RPC_INVALID_ARGUMENT;
    if (length == 1) {
        reply.length = 1;
        reply.words[0] = words[0] + 1;
        status = PROTECTED_RPC_OK;
    } else if (length == 2) {
        status = sel4_rpc_kv_get(words[0], words[1], &reply);
    } else if (length == 3) {
        status = sel4_rpc_compute(words[0], words[1], &reply);
    }
    words[0] = reply.words[0];
    words[1] = reply.words[1];
    words[2] = 0;
    words[3] = 0;
    return bp_rpc_reply_meta(reply.length, (uint8_t)status);
}
/* The checked adapter passes an ordinary bounded C message to this service.
 * The caller badge is authenticated by the binding. */
static protected_rpc_status_t word_handler(
    void *cookie, uint64_t badge, protected_rpc_message_t *message)
{
    const uint64_t *allowed = cookie;
    if (badge != allowed[0] && (allowed[1] == 0 || badge != allowed[1])) {
        message->length = 0;
        return PROTECTED_RPC_DENIED;
    }
    if (message->length == 1) {
        message->words[0]++;
        return PROTECTED_RPC_OK;
    }
    const uint8_t length = message->length;
    message->length = 0;
    if (length == 2) {
        return sel4_rpc_kv_get(message->words[0], message->words[1], message);
    }
    if (length == 3) {
        return sel4_rpc_compute(message->words[0], message->words[1], message);
    }
    return PROTECTED_RPC_INVALID_ARGUMENT;
}
static protected_rpc_word_service_t word_service = {
    .handler = word_handler, .cookie = server_expected_badge,
};
static protected_rpc_blackparrot_lean_server_t word_entry;
static const protected_rpc_blackparrot_lean_server_t lean_server = {
    .handler = lean_handler,
    .cookie = server_expected_badge,
};
#endif

int main(int argc, char **argv)
{
#if defined(CONFIG_PLAT_BLACKPARROT) && defined(CONFIG_BLACKPARROT_RPC_RETARGET)
    if (argc == 4
        && strtoull(argv[3], NULL, 0) == SEL4_RPC_SECOND_CLIENT_MAGIC) {
        /* Client mode: a second caller in its own VSpace binds to the already
         * prepared server and alternates calls with the first client. */
        const protected_rpc_endpoint_t ep = {
            .opaque = (seL4_CPtr)strtoull(argv[0], NULL, 0)};
        const uint64_t calls = strtoull(argv[1], NULL, 0);
        const seL4_CPtr done = (seL4_CPtr)strtoull(argv[2], NULL, 0);
        uint64_t ok = 0;
        if (protected_rpc_blackparrot_join(ep) == PROTECTED_RPC_OK) {
            for (uint64_t call = 0; call < calls; call++) {
                protected_rpc_message_t request = {.length = 1, .words = {41}};
                const protected_rpc_word_result_t result = protected_rpc_call_words(ep, &request);
                if (result.disposition == PROTECTED_RPC_ATTEMPT_COMPLETED
                    && result.status == PROTECTED_RPC_OK
                    && request.length == 1 && request.words[0] == 42) {
                    ok++;
                }
                seL4_Yield();
            }
            (void)protected_rpc_blackparrot_unbind(ep);
        }
        seL4_Send(done, seL4_MessageInfo_new(ok, 0, 0, 0));
        for (;;) {
            seL4_Yield();
        }
    }
#endif
    if (argc != 4 && argc != 7) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }

    const seL4_CPtr endpoint = (seL4_CPtr)strtoull(argv[0], NULL, 0);
    const seL4_CPtr control = (seL4_CPtr)strtoull(argv[1], NULL, 0);
    const uintptr_t shared_base = (uintptr_t)strtoull(argv[2], NULL, 0);
    const uint64_t region_token = strtoull(argv[3], NULL, 0);
    if (endpoint == 0 || control == 0 || shared_base == 0
        || region_token == 0) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }

    server_region = (protected_rpc_region_binding_t) {
        .region = {.opaque = region_token},
        .local_base = (void *)shared_base,
        .size = UINT64_C(1) << seL4_PageBits,
        .access = PROTECTED_RPC_ACCESS_READ,
    };
    server_config = (protected_rpc_server_config_t) {
        .handler = sel4_rpc_bounded_search_service,
        .regions = &server_region,
        .region_count = 1,
        .max_requests = SERVER_SOFTWARE_CALLS,
        .cookie = server_expected_badge,
    };

    /* Publish the hardware entry and its trusted C runtime state before the
     * ordinary server blocks on the endpoint. */
#ifdef CONFIG_PLAT_BLACKPARROT
    protected_rpc_blackparrot_server_runtime_t runtime;
    protected_rpc_blackparrot_server_runtime_t thread_runtime;
    if (protected_rpc_blackparrot_server_prepare(&server_config, &runtime)
        != PROTECTED_RPC_OK
        || protected_rpc_blackparrot_server_prepare_thread(
               &server_config, &thread_runtime)
        != PROTECTED_RPC_OK) {
        return PROTECTED_RPC_BACKEND_ERROR;
    }
    seL4_SetMR(0, runtime.server_entry);
    seL4_SetMR(1, runtime.server_gp);
    seL4_SetMR(2, runtime.server_tp);
    seL4_SetMR(3, thread_runtime.server_entry);
    protected_rpc_blackparrot_server_runtime_t lean_runtime;
    if (protected_rpc_blackparrot_server_prepare_lean(&lean_server, &lean_runtime)
        != PROTECTED_RPC_OK) {
        return PROTECTED_RPC_BACKEND_ERROR;
    }
    seL4_SetMR(4, lean_runtime.server_entry);
    seL4_SetMR(5, lean_runtime.server_tp);
    protected_rpc_blackparrot_server_runtime_t word_runtime;
    if (protected_rpc_blackparrot_server_prepare_words(
            &word_service, &word_entry, &word_runtime) != PROTECTED_RPC_OK) {
        return PROTECTED_RPC_BACKEND_ERROR;
    }
    /* Both word paths use the same protected trampoline. */
    seL4_SetMR(6, word_runtime.server_tp);
    protected_rpc_blackparrot_server_runtime_t library_runtime;
    library_counter = 73;
    if (protected_rpc_blackparrot_server_prepare_library(
            &library_config, &library_entry, &library_runtime) != PROTECTED_RPC_OK)
        return PROTECTED_RPC_BACKEND_ERROR;
    seL4_SetMR(7, library_runtime.server_entry);
    seL4_SetMR(8, library_runtime.server_tp);
    const seL4_Word control_words = 9;
#else
    seL4_SetMR(0, 0);
    seL4_SetMR(1, 0);
    seL4_SetMR(2, 0);
    const seL4_Word control_words = 3;
#endif
    seL4_Send(control, seL4_MessageInfo_new(0, 0, 0, control_words));

    if (argc == 7) {
        const seL4_CPtr request_notification =
            (seL4_CPtr)strtoull(argv[4], NULL, 0);
        const seL4_CPtr reply_notification =
            (seL4_CPtr)strtoull(argv[5], NULL, 0);
        volatile sel4_rpc_notification_mailbox_t *mailbox =
            (void *)(uintptr_t)strtoull(argv[6], NULL, 0);
        if (request_notification == 0 || reply_notification == 0
            || mailbox == NULL
            || serve_notifications(request_notification, reply_notification,
                                   mailbox) != PROTECTED_RPC_OK) {
            return PROTECTED_RPC_BACKEND_ERROR;
        }
    }

#ifdef CONFIG_PLAT_BLACKPARROT
    /* The server receives on an unbadged cap, while the caller binds and
     * invokes through its minted cap. Both the ordinary and protected paths
     * must authenticate the same kernel-derived nonzero badge. */
    server_expected_badge[0] = SEL4_RPC_SEARCH_CALLER_BADGE;
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    server_expected_badge[1] = 777;
#endif
#endif

#if defined(CONFIG_PLAT_BLACKPARROT) && !defined(SEL4_RPC_FAULT_INJECTION)
    if (argc == 7) {
        seL4_Word badge;
        unsigned messages = 0;
        for (unsigned pass = 0; pass < SEL4_RPC_KVAPP_BATCH_PASSES; pass++) {
            unsigned limit = sel4_rpc_kvapp_batch_limit(pass);
            for (unsigned r = 0; r < SEL4_RPC_KVAPP_REQUESTS; r++) {
                messages += (sel4_rpc_kvapp_key_count(r) + limit - 1) / limit;
            }
        }
        seL4_MessageInfo_t request = seL4_Recv(endpoint, &badge);
        for (unsigned r = 0; r < messages; r++) {
            unsigned count = seL4_MessageInfo_get_length(request);
            int ok = badge == SEL4_RPC_SEARCH_CALLER_BADGE && count > 0
                     && count <= SEL4_RPC_KVAPP_MAX_KEYS && !seL4_MessageInfo_get_label(request);
            for (unsigned i = 0; ok && i < count; i++) {
                protected_rpc_message_t result = {0};
                ok = sel4_rpc_kv_get(SEL4_RPC_OP_BTREE_GET, seL4_GetMR(i), &result) == PROTECTED_RPC_OK;
                seL4_SetMR(i, result.words[1]);
            }
            seL4_MessageInfo_t reply = seL4_MessageInfo_new(ok ? 0 : 1, 0, 0, ok ? count : 0);
            if (r + 1 == messages) seL4_Reply(reply);
            else request = seL4_ReplyRecv(endpoint, reply, &badge);
        }
    }
#endif
    const protected_rpc_status_t status = protected_rpc_serve(
        (protected_rpc_endpoint_t){.opaque = endpoint}, &server_config);

    /* Let the test destroy the process only after the final reply completed. */
    seL4_Send(control, seL4_MessageInfo_new(status, 0, 0, 0));
    for (;;) {
        seL4_Yield();
    }
}
