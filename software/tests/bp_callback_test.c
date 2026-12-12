#include "prpc_blackparrot.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static prpc_packet mailbox;
static prpc_blackparrot binding = {.capability = 1, .shared = &mailbox, .shared_size = sizeof(mailbox)};
static unsigned callbacks, gates;
static uint32_t operation;
static uint64_t sequence;
static int decline_resume;

static int host(void *cookie, uint32_t method, const uint64_t in[4], uint64_t out[4])
{
    assert(cookie == &callbacks && method == 20 && in[0] == 7);
    prpc_call recursive = {.method = 1};
    prpc_result result;
    assert(prpc_blackparrot_call(&binding, &recursive, &result) == PRPC_BUSY);
    callbacks++;
    out[0] = in[0] * 2;
    return PRPC_OK;
}

/* A cooperative service issues one callback during each lifecycle operation. */
uint64_t prpc_test_gate(uint64_t cap, uint64_t offset, uint64_t capacity,
                        uint64_t *size, uint64_t *meta)
{
    assert(cap == binding.capability && !offset && capacity == sizeof(prpc_header));
    gates++;
    if (mailbox.kind != PRPC_CALLBACK_REPLY) {
        operation = mailbox.kind;
        sequence = mailbox.sequence;
        mailbox.header = (prpc_header){.abi = PRPC_WIRE_ABI, .kind = PRPC_CALLBACK,
            .method = 20, .sequence = sequence, .words = {7}};
    } else {
        assert(mailbox.sequence == sequence && mailbox.method == 20);
        assert(mailbox.status == (binding.callback ? PRPC_OK : PRPC_UNSUPPORTED));
        assert(mailbox.words[0] == (binding.callback ? 14u : 0u));
        if (decline_resume) return 1;
        mailbox.header = (prpc_header){.abi = PRPC_WIRE_ABI, .kind = operation,
            .sequence = sequence, .words = {14}};
    }
    *size = sizeof(prpc_header);
    *meta = 1;
    return 0;
}

int main(void)
{
    binding.callback = host;
    binding.callback_cookie = &callbacks;
    prpc_packet p = {.abi = PRPC_WIRE_ABI, .kind = PRPC_INIT};
    assert(!prpc_blackparrot_exchange(&binding, &p) && p.words[0] == 14);
    prpc_call c = {0};
    prpc_result r;
    assert(!prpc_blackparrot_call(&binding, &c, &r) && r.words[0] == 14);
    binding.flags = PRPC_BP_STAGED;
    assert(!prpc_blackparrot_call(&binding, &c, &r) && r.words[0] == 14);
    binding.callback = NULL;
    p = (prpc_packet){.abi = PRPC_WIRE_ABI, .kind = PRPC_CLOSE};
    assert(!prpc_blackparrot_exchange(&binding, &p));
    assert(callbacks == 3 && gates == 8);
    decline_resume = 1;
    assert(prpc_blackparrot_exchange(&binding, &p) == PRPC_COMMITTED_FAILED);
    assert(prpc_blackparrot_exchange(&binding, &p) == PRPC_REVOKED && gates == 10);
    puts("PASS BlackParrot callback dispatch, same-binding busy, disabled handler and committed resume failure");
    return 0;
}
