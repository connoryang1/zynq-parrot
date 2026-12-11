#include <assert.h>
#include <stdint.h>
#include <pthread.h>

#include "blackparrot_rpc_abi.h"
#include "protected_rpc_backend.h"
#include "protected_rpc_blackparrot.h"

static uint64_t arch_outcome;
static uint64_t arch_reply_meta;
static uint64_t expected_token;
static unsigned arch_calls;
static unsigned software_calls;

uint64_t protected_rpc_blackparrot_arch_call(
    uint64_t token, uint64_t words[BP_RPC_MAX_WORDS], uint64_t request_meta,
    uint64_t *reply_meta)
{
    assert(token == expected_token);
    assert(bp_rpc_request_meta_valid(request_meta));
    arch_calls++;
    for (size_t word = 0; word < BP_RPC_MAX_WORDS; word++) {
        words[word] += UINT64_C(0x100) + word;
    }
    *reply_meta = arch_reply_meta;
    return arch_outcome;
}

static protected_rpc_status_t software_call(
    protected_rpc_endpoint_t endpoint,
    const protected_rpc_message_t *request,
    protected_rpc_attempt_result_t *result)
{
    (void)endpoint;
    (void)request;
    software_calls++;
    result->disposition = PROTECTED_RPC_ATTEMPT_COMPLETED;
    result->status = PROTECTED_RPC_OK;
    result->path = PROTECTED_RPC_PATH_SOFTWARE;
    result->reply.length = 1;
    result->reply.words[0] = UINT64_C(0x534f4654);
    return result->status;
}

const protected_rpc_backend_t protected_rpc_software_backend = {
    .try_call = software_call,
};

static void reset_arch(uint64_t outcome, uint64_t meta)
{
    arch_outcome = outcome;
    arch_reply_meta = meta;
    arch_calls = 0;
    software_calls = 0;
}

/* The owning caller stays attached while a sibling attaches and detaches.
 * pthread_join orders the two mock invocations and all accesses to the mock. */
static void *sibling_call(void *unused)
{
    (void)unused;
    protected_rpc_endpoint_t endpoint = {.opaque = 12};
    assert(protected_rpc_blackparrot_attach(endpoint, 102) == PROTECTED_RPC_OK);
    expected_token = 102;
    reset_arch(BP_RPC_OUTCOME_COMPLETED, bp_rpc_reply_meta(1, 0));
    protected_rpc_message_t msg = {.length = 1};
    assert(protected_rpc_call_words(endpoint, &msg).status == PROTECTED_RPC_OK);
    assert(arch_calls == 1);
    assert(protected_rpc_blackparrot_detach(endpoint) == PROTECTED_RPC_OK);
    return NULL;
}

static void check_thread_bindings(void)
{
    protected_rpc_endpoint_t owner = {.opaque = 11};
    assert(protected_rpc_blackparrot_attach(owner, 101) == PROTECTED_RPC_OK);
    pthread_t sibling;
    assert(pthread_create(&sibling, NULL, sibling_call, NULL) == 0);
    assert(pthread_join(sibling, NULL) == 0);
    expected_token = 101;
    reset_arch(BP_RPC_OUTCOME_COMPLETED, bp_rpc_reply_meta(1, 0));
    protected_rpc_message_t msg = {.length = 1};
    assert(protected_rpc_call_words(owner, &msg).status == PROTECTED_RPC_OK);
    assert(arch_calls == 1);
    assert(protected_rpc_blackparrot_detach(owner) == PROTECTED_RPC_OK);
}

int main(void)
{
    check_thread_bindings();
    const protected_rpc_endpoint_t endpoint = {.opaque = 7};
    const protected_rpc_endpoint_t other = {.opaque = 8};
    const protected_rpc_message_t request = {
        .length = 2,
        .words = {10, 20},
    };
    protected_rpc_call_result_t result;
    protected_rpc_call_options_t options = {
        .route = PROTECTED_RPC_ROUTE_HARDWARE,
    };
    expected_token = UINT64_C(0x123456789abcdef0);

    assert(protected_rpc_blackparrot_attach(endpoint, expected_token)
           == PROTECTED_RPC_OK);
    assert(protected_rpc_blackparrot_attach(other, expected_token)
           == PROTECTED_RPC_DENIED);

    /* Public word calls never retry. Only a completed, valid reply is exposed. */
    protected_rpc_message_t words = request;
    reset_arch(BP_RPC_OUTCOME_COMPLETED, bp_rpc_reply_meta(2, PROTECTED_RPC_OK));
    protected_rpc_word_result_t word_call = protected_rpc_call_words(endpoint, &words);
    assert(word_call.disposition == PROTECTED_RPC_ATTEMPT_COMPLETED);
    assert(word_call.status == PROTECTED_RPC_OK && words.length == 2);
    assert(words.words[0] == 0x10a && words.words[1] == 0x115);
    assert(words.words[2] == 0 && words.words[3] == 0);
    assert(arch_calls == 1 && software_calls == 0);

    reset_arch(BP_RPC_OUTCOME_NOT_STARTED, 0);
    words = request;
    word_call = protected_rpc_call_words(other, &words);
    assert(word_call.disposition == PROTECTED_RPC_ATTEMPT_FALLBACK_SAFE);
    assert(word_call.status == PROTECTED_RPC_UNSUPPORTED && arch_calls == 0);
    words.length = PROTECTED_RPC_MAX_WORDS + 1;
    word_call = protected_rpc_call_words(endpoint, &words);
    assert(word_call.disposition == PROTECTED_RPC_ATTEMPT_REJECTED);
    assert(word_call.status == PROTECTED_RPC_INVALID_ARGUMENT && words.length == 0);
    assert(arch_calls == 0 && software_calls == 0);
    words = request;
    word_call = protected_rpc_call_words(endpoint, &words);
    assert(word_call.disposition == PROTECTED_RPC_ATTEMPT_FALLBACK_SAFE);
    assert(word_call.status == PROTECTED_RPC_UNSUPPORTED && words.length == 0);
    assert(arch_calls == 1 && software_calls == 0);

    reset_arch(BP_RPC_OUTCOME_COMPLETED, UINT64_MAX);
    words = request;
    word_call = protected_rpc_call_words(endpoint, &words);
    assert(word_call.disposition == PROTECTED_RPC_ATTEMPT_COMMITTED_FAILED);
    assert(word_call.status == PROTECTED_RPC_BACKEND_ERROR && !words.length);
    assert(arch_calls == 1 && software_calls == 0);
    assert(protected_rpc_blackparrot_detach(endpoint) == PROTECTED_RPC_OK);
    assert(protected_rpc_blackparrot_attach(endpoint, ++expected_token) == PROTECTED_RPC_OK);

    reset_arch(BP_RPC_OUTCOME_COMMITTED_FAILED, bp_rpc_failure_meta(BP_RPC_FAILURE_SERVER_FAULT));
    words = request;
    word_call = protected_rpc_call_words(endpoint, &words);
    assert(word_call.disposition == PROTECTED_RPC_ATTEMPT_COMMITTED_FAILED);
    assert(word_call.status == PROTECTED_RPC_SERVER_FAULT && !words.length);
    assert(arch_calls == 1 && software_calls == 0);
    words = request;
    word_call = protected_rpc_call_words(endpoint, &words);
    assert(word_call.disposition == PROTECTED_RPC_ATTEMPT_FALLBACK_SAFE);
    assert(word_call.status == PROTECTED_RPC_REVOKED && arch_calls == 1);
    assert(protected_rpc_blackparrot_detach(endpoint) == PROTECTED_RPC_OK);
    assert(protected_rpc_blackparrot_attach(endpoint, ++expected_token) == PROTECTED_RPC_OK);

    reset_arch(BP_RPC_OUTCOME_COMPLETED,
               bp_rpc_reply_meta(2, PROTECTED_RPC_OK));
    assert(protected_rpc_call(endpoint, &request, &options, &result)
           == PROTECTED_RPC_OK);
    assert(arch_calls == 1 && software_calls == 0);
    assert(result.path == PROTECTED_RPC_PATH_HARDWARE);
    assert(result.reply.length == 2);
    assert(result.reply.words[0] == UINT64_C(0x10a));
    assert(result.reply.words[1] == UINT64_C(0x115));

    reset_arch(BP_RPC_OUTCOME_REVOKED, 0);
    assert(protected_rpc_call(endpoint, &request, &options, &result)
           == PROTECTED_RPC_REVOKED);
    assert(arch_calls == 1 && software_calls == 0);
    expected_token++;
    assert(protected_rpc_blackparrot_attach(endpoint, expected_token)
           == PROTECTED_RPC_OK);

    options.route = PROTECTED_RPC_ROUTE_AUTO;
    reset_arch(BP_RPC_OUTCOME_REVOKED, 0);
    assert(protected_rpc_call(endpoint, &request, &options, &result)
           == PROTECTED_RPC_OK);
    assert(arch_calls == 1 && software_calls == 1);
    assert(result.path == PROTECTED_RPC_PATH_SOFTWARE);
    expected_token++;
    assert(protected_rpc_blackparrot_attach(endpoint, expected_token)
           == PROTECTED_RPC_OK);

    reset_arch(BP_RPC_OUTCOME_NOT_STARTED, 0);
    assert(protected_rpc_call(endpoint, &request, &options, &result)
           == PROTECTED_RPC_OK);
    assert(arch_calls == 1 && software_calls == 1);
    assert(result.path == PROTECTED_RPC_PATH_SOFTWARE);

    reset_arch(BP_RPC_OUTCOME_COMMITTED_FAILED, 0);
    assert(protected_rpc_call(endpoint, &request, &options, &result)
           == PROTECTED_RPC_BACKEND_ERROR);
    assert(arch_calls == 1 && software_calls == 0);
    expected_token++;
    assert(protected_rpc_blackparrot_attach(endpoint, expected_token)
           == PROTECTED_RPC_DENIED);
    assert(protected_rpc_blackparrot_detach(endpoint) == PROTECTED_RPC_OK);
    assert(protected_rpc_blackparrot_attach(endpoint, expected_token)
           == PROTECTED_RPC_OK);

    reset_arch(BP_RPC_OUTCOME_COMMITTED_FAILED,
               bp_rpc_failure_meta(BP_RPC_FAILURE_SERVER_FAULT));
    assert(protected_rpc_call(endpoint, &request, &options, &result)
           == PROTECTED_RPC_SERVER_FAULT);
    assert(arch_calls == 1 && software_calls == 0);
    assert(result.path == PROTECTED_RPC_PATH_HARDWARE);
    assert(result.reply.length == 0);

    reset_arch(BP_RPC_OUTCOME_COMPLETED,
               bp_rpc_reply_meta(1, PROTECTED_RPC_OK));
    options.route = PROTECTED_RPC_ROUTE_HARDWARE;
    assert(protected_rpc_call(endpoint, &request, &options, &result)
           == PROTECTED_RPC_REVOKED);
    assert(arch_calls == 0 && software_calls == 0);
    options.route = PROTECTED_RPC_ROUTE_AUTO;
    assert(protected_rpc_call(endpoint, &request, &options, &result)
           == PROTECTED_RPC_OK);
    assert(arch_calls == 0 && software_calls == 1);
    assert(result.path == PROTECTED_RPC_PATH_SOFTWARE);

    expected_token++;
    assert(protected_rpc_blackparrot_detach(endpoint) == PROTECTED_RPC_OK);
    assert(protected_rpc_blackparrot_attach(endpoint, expected_token)
           == PROTECTED_RPC_OK);

    reset_arch(BP_RPC_OUTCOME_COMMITTED_FAILED,
               bp_rpc_failure_meta(BP_RPC_FAILURE_CANCELED));
    assert(protected_rpc_call(endpoint, &request, &options, &result)
           == PROTECTED_RPC_CANCELED);
    assert(arch_calls == 1 && software_calls == 0);
    expected_token++;
    assert(protected_rpc_blackparrot_detach(endpoint) == PROTECTED_RPC_OK);
    assert(protected_rpc_blackparrot_attach(endpoint, expected_token)
           == PROTECTED_RPC_OK);

    reset_arch(BP_RPC_OUTCOME_COMPLETED, UINT64_C(1) << 16);
    assert(protected_rpc_call(endpoint, &request, &options, &result)
           == PROTECTED_RPC_BACKEND_ERROR);
    assert(arch_calls == 1 && software_calls == 0);
    expected_token++;
    assert(protected_rpc_blackparrot_detach(endpoint) == PROTECTED_RPC_OK);
    assert(protected_rpc_blackparrot_attach(endpoint, expected_token)
           == PROTECTED_RPC_OK);

    reset_arch(BP_RPC_OUTCOME_COMPLETED, 0);
    assert(protected_rpc_call(other, &request, &options, &result)
           == PROTECTED_RPC_OK);
    assert(arch_calls == 0 && software_calls == 1);

    assert(protected_rpc_blackparrot_detach(endpoint) == PROTECTED_RPC_OK);
    assert(protected_rpc_blackparrot_detach(endpoint) == PROTECTED_RPC_REVOKED);
    return 0;
}
