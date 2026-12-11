#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include "blackparrot_rpc_abi.h"
#include "protected_rpc_blackparrot.h"
#include "protected_rpc_backend.h"
#include "sel4_rpc_search_service.h"
#include "handlers.h"

static protected_rpc_blackparrot_lean_server_t entry;
static unsigned calls[PROTECTED_RPC_MAX_WORDS + 1];
static uint64_t badge = SEL4_RPC_SEARCH_CALLER_BADGE;

uint64_t protected_rpc_blackparrot_arch_call(uint64_t token, uint64_t words[4],
                                              uint64_t meta, uint64_t *reply_meta)
{
    assert(token == 42 && bp_rpc_request_meta_valid(meta));
    unsigned n = bp_rpc_request_length(meta);
    assert(n > 0 && n <= 4);
    calls[n]++;
    *reply_meta = entry.handler(entry.cookie, badge, meta, words);
    assert(*reply_meta == bp_rpc_reply_meta(n, PROTECTED_RPC_OK));
    return BP_RPC_OUTCOME_COMPLETED;
}

static uint64_t unused_clock(void)
{
    return 0;
}

int main(void)
{
    protected_rpc_blackparrot_server_runtime_t runtime;
    protected_rpc_word_service_t service = {.handler = batch_word_handler, .cookie = &badge};
    protected_rpc_endpoint_t endpoint = {.opaque = 7};
    assert(protected_rpc_blackparrot_server_prepare_words(&service, &entry, &runtime)
           == PROTECTED_RPC_OK);
    assert(protected_rpc_blackparrot_attach(endpoint, 42) == PROTECTED_RPC_OK);
    sel4_rpc_kvapp_result_t result;
    uint64_t samples[SEL4_RPC_KVAPP_MEASURED];
    sel4_rpc_kvapp_run(NULL, kvapp_checked_batch, &endpoint, unused_clock, samples, &result);
    assert(result.failures == 0 && result.lookups == SEL4_RPC_KVAPP_LOOKUPS);
    assert(result.checksum == UINT64_C(0xc847fc939ad9c437));
    assert(calls[1] == 18 && calls[2] == 18 && calls[3] == 18 && calls[4] == 54);
    printf("PASS native checked transport hook: calls by length %u/%u/%u/%u, "
           "lookups=%" PRIu64 ", checksum=%#" PRIx64 "\n",
           calls[1], calls[2], calls[3], calls[4], result.lookups, result.checksum);
}
