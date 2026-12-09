#include <assert.h>
#include <stdint.h>
#include <string.h>

#include <sel4/sel4.h>

#include "blackparrot_rpc_abi.h"
#include "protected_rpc_blackparrot.h"

seL4_Word mock_sel4_mrs[16];

seL4_MessageInfo_t seL4_Call(seL4_CPtr endpoint, seL4_MessageInfo_t info)
{
    (void)endpoint;
    return info;
}

seL4_MessageInfo_t seL4_Recv(seL4_CPtr endpoint, seL4_Word *badge)
{
    (void)endpoint;
    (void)badge;
    return seL4_MessageInfo_new(0, 0, 0, 0);
}

seL4_MessageInfo_t seL4_ReplyRecv(
    seL4_CPtr endpoint, seL4_MessageInfo_t info, seL4_Word *badge)
{
    (void)endpoint;
    (void)badge;
    return info;
}

void seL4_Reply(seL4_MessageInfo_t info)
{
    (void)info;
}

static uint64_t seen_badge;
static protected_rpc_message_t seen_request;
static unsigned handler_calls;

static protected_rpc_status_t test_handler(
    const protected_rpc_call_context_t *context,
    const protected_rpc_message_t *request,
    protected_rpc_message_t *reply, void *cookie)
{
    (void)cookie;
    handler_calls++;
    seen_badge = protected_rpc_caller_badge(context);
    seen_request = *request;
    reply->length = 2;
    reply->words[0] = request->words[0] + 1;
    reply->words[1] = request->words[1] + 2;
    return PROTECTED_RPC_OK;
}

static protected_rpc_status_t checked_service(
    void *cookie, uint64_t badge, protected_rpc_message_t *message)
{
    assert(badge == 7 && message->length == 1 && message->words[1] == 0);
    if (message->words[0] == 99) {
        message->length = PROTECTED_RPC_MAX_WORDS + 1;
    } else {
        message->words[0] += *(unsigned *)cookie;
    }
    return PROTECTED_RPC_OK;
}

int main(void)
{
    const protected_rpc_server_config_t config = {
        .handler = test_handler,
    };
    protected_rpc_blackparrot_server_runtime_t runtime;
    memset(&runtime, 0xa5, sizeof(runtime));
    assert(protected_rpc_blackparrot_server_prepare(&config, &runtime)
           == PROTECTED_RPC_OK);
    assert(runtime.server_entry != 0);
    assert(runtime.server_gp == UINT64_C(0x4750));
    assert(runtime.server_tp == (uint64_t)(uintptr_t)&config);
    assert(runtime.binding_flags == 0);
    assert(protected_rpc_blackparrot_server_prepare_thread(&config, &runtime)
           == PROTECTED_RPC_OK);
    assert(runtime.server_entry != 0);
    assert(runtime.server_gp == UINT64_C(0x4750));
    assert(runtime.server_tp == (uint64_t)(uintptr_t)&config);
    assert(runtime.binding_flags == PROTECTED_RPC_BLACKPARROT_BIND_THREAD_RESUME);

    protected_rpc_blackparrot_library_entry_t library;
    assert(protected_rpc_blackparrot_server_prepare_library(&config, &library, &runtime)
           == PROTECTED_RPC_OK);
    assert(runtime.server_tp == (uintptr_t)&library && runtime.binding_flags == 0);
    assert(library.config == &config && library.thread_pointer == UINT64_C(0x5450));
    assert(protected_rpc_blackparrot_server_prepare_library(&config, NULL, &runtime)
           == PROTECTED_RPC_INVALID_ARGUMENT && !runtime.server_entry);

    uint64_t words[PROTECTED_RPC_MAX_WORDS];
    unsigned increment = 3;
    protected_rpc_word_service_t service = {checked_service, &increment};
    protected_rpc_blackparrot_lean_server_t entry;
    assert(protected_rpc_blackparrot_server_prepare_words(&service, &entry, &runtime)
           == PROTECTED_RPC_OK);
    assert(runtime.server_tp == (uint64_t)(uintptr_t)&entry);
    words[0] = 41;
    words[1] = words[2] = words[3] = UINT64_MAX;
    assert(entry.handler(entry.cookie, 7, 1, words) == bp_rpc_reply_meta(1, PROTECTED_RPC_OK));
    assert(words[0] == 44 && !words[1] && !words[2] && !words[3]);
    words[0] = 99;
    assert(entry.handler(entry.cookie, 7, 1, words) ==
           bp_rpc_reply_meta(0, PROTECTED_RPC_BACKEND_ERROR));
    assert(!words[0] && !words[1] && !words[2] && !words[3]);
    assert(entry.handler(entry.cookie, 7, UINT64_MAX, words) ==
           bp_rpc_reply_meta(0, PROTECTED_RPC_INVALID_ARGUMENT));
    assert(protected_rpc_blackparrot_server_prepare_words(NULL, &entry, &runtime)
           == PROTECTED_RPC_INVALID_ARGUMENT && !runtime.server_entry);
    uint64_t reply_meta;
    for (uint8_t length = 0; length <= PROTECTED_RPC_MAX_WORDS; length++) {
        for (size_t word = 0; word < PROTECTED_RPC_MAX_WORDS; word++) {
            words[word] = 10 * (word + 1);
        }
        reply_meta = UINT64_MAX;
        assert(protected_rpc_blackparrot_server_test_dispatch(
                   &config, UINT64_C(0x5e1a), bp_rpc_request_meta(length),
                   words, &reply_meta)
               == PROTECTED_RPC_OK);
        assert(handler_calls == (unsigned)length + 1);
        assert(seen_badge == UINT64_C(0x5e1a));
        assert(seen_request.length == length);
        assert(words[0] == (length >= 1 ? 11 : 1));
        assert(words[1] == (length >= 2 ? 22 : 2));
        assert(words[2] == 0 && words[3] == 0);
        assert(bp_rpc_reply_meta_valid(reply_meta));
        assert(bp_rpc_reply_length(reply_meta) == 2);
        assert(bp_rpc_reply_status(reply_meta) == PROTECTED_RPC_OK);
    }

    words[0] = words[1] = words[2] = words[3] = UINT64_MAX;
    reply_meta = UINT64_MAX;
    assert(protected_rpc_blackparrot_server_test_dispatch(
               &config, 7, UINT64_C(1) << 8, words, &reply_meta)
           == PROTECTED_RPC_INVALID_ARGUMENT);
    assert(handler_calls == PROTECTED_RPC_MAX_WORDS + 1);
    for (size_t word = 0; word < PROTECTED_RPC_MAX_WORDS; word++) {
        assert(words[word] == 0);
    }
    assert(bp_rpc_reply_length(reply_meta) == 0);
    assert(bp_rpc_reply_status(reply_meta) == PROTECTED_RPC_INVALID_ARGUMENT);

    memset(&runtime, 0xa5, sizeof(runtime));
    assert(protected_rpc_blackparrot_server_prepare(NULL, &runtime)
           == PROTECTED_RPC_INVALID_ARGUMENT);
    assert(runtime.server_entry == 0 && runtime.server_gp == 0
           && runtime.server_tp == 0);
    assert(runtime.binding_flags == 0);
    return 0;
}
