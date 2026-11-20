#include "prpc_blackparrot.h"
#include <assert.h>
#include <stdalign.h>
#include <stdio.h>
#include <string.h>

static int invokes, init_calls, fini_calls;
static int init(prpc_context *c, const void *p, size_t n)
{
    (void)p; (void)n;
    init_calls++;
    c->state = prpc_alloc(&c->persistent, sizeof(uint64_t));
    return !c->state;
}
static int invoke(prpc_context *c, uint32_t op, const uint64_t in[4],
                  prpc_buffer *b, size_t n, uint64_t out[4])
{
    (void)op; (void)in; (void)b; (void)n;
    invokes++;
    out[0] = ++*(uint64_t *)c->state;
    return 0;
}
static void fini(prpc_context *c) { (void)c; fini_calls++; }
static const prpc_plugin plugin = {PRPC_ABI, init, invoke, fini};
static alignas(max_align_t) unsigned char heap[256], scratch[256];
static unsigned char mailbox[sizeof(prpc_packet) + 32];
static prpc_server server;
static uint64_t outcome;
static int gate_calls;
static uint64_t last_length;
static int inject_failure_status, replay;
static prpc_packet previous;
uint64_t prpc_test_gate(uint64_t token, uint64_t offset, uint64_t size,
                        uint64_t *reply, uint64_t *meta)
{
    assert(token == 123);
    gate_calls++;
    last_length = size;
    if (outcome) return outcome;
    if (replay) {
        memcpy(mailbox + offset, &previous, prpc_packet_size(&previous));
        *reply = prpc_packet_size(&previous); *meta = 1;
        return 0;
    }
    prpc_packet private_packet;
    *reply = prpc_blackparrot_serve(&server, mailbox, sizeof(mailbox),
                                    offset, size, &private_packet);
    if (!*reply) *reply = prpc_packet_size(&private_packet);
    else *reply = UINT64_MAX;
    if (inject_failure_status) {
        private_packet.status = PRPC_NOT_STARTED;
        memcpy(mailbox + offset, &private_packet, prpc_packet_size(&private_packet));
    }
    memcpy(&previous, mailbox + offset, prpc_packet_size(&private_packet));
    *meta = 1;
    return 0;
}
int main(void)
{
    prpc_arena a = {heap, sizeof(heap), 0};
    assert(!prpc_alloc(&a, SIZE_MAX));
    assert(prpc_alloc(&a, 3) == heap);
    void *aligned = prpc_alloc(&a, 8);
    assert((uintptr_t)aligned % alignof(max_align_t) == 0);
    a.used = SIZE_MAX; assert(!prpc_alloc(&a, 1));
    char bytes[32] = {0};
    prpc_call c = {.count = 2, .buffers = {{bytes, 8, PRPC_IN}, {bytes + 4, 8, PRPC_OUT}}};
    prpc_packet p;
    assert(prpc_pack(&c, &p) == PRPC_INVALID);
    c.buffers[1].data = bytes + 8;
    assert(prpc_pack(&c, &p) == 0);
    p.spans[1].offset = UINT32_MAX; assert(!prpc_packet_valid(&p));
    assert(prpc_pack(&c, &p) == 0);
    p.spans[1].size = 9; p.used++;
    prpc_result r;
    assert(prpc_unpack(&c, &p, &r) == PRPC_PROTOCOL);
    for (size_t i = 0; i < sizeof(bytes); i++) assert(bytes[i] == 0);
    c.count = 1; c.buffers[0].size = SIZE_MAX;
    assert(prpc_pack(&c, &p) == PRPC_INVALID);
    c.buffers[0] = (prpc_buffer){(void *)(UINTPTR_MAX - 1), 8, PRPC_IN};
    assert(prpc_pack(&c, &p) == PRPC_INVALID);

    server = (prpc_server){.plugin = &plugin, .context = {
        .persistent = {heap, sizeof(heap), 0}, .scratch = {scratch, sizeof(scratch), 0}}};
    prpc_blackparrot binding = {.capability = 123, .shared = mailbox,
        .shared_size = sizeof(mailbox), .offset = 16};
    memset(mailbox, 0xa5, sizeof(mailbox));
    p = (prpc_packet){.abi = PRPC_WIRE_ABI, .kind = PRPC_INIT, .used = 8};
    assert(prpc_blackparrot_exchange(&binding, &p) == 0 && init_calls == 1);
    assert(last_length == offsetof(prpc_packet, data) + 8);
    for (size_t i = 16 + last_length; i < sizeof(mailbox); i++) assert(mailbox[i] == 0xa5);
    prpc_packet local;
    assert(prpc_blackparrot_serve(&server, mailbox, sizeof(mailbox), 16,
        last_length - 1, &local) == PRPC_INVALID);
    assert(prpc_blackparrot_serve(&server, mailbox, sizeof(mailbox), 16,
        offsetof(prpc_packet, data) - 1, &local) == PRPC_INVALID);
    assert(prpc_blackparrot_exchange(&binding, &p) == PRPC_BUSY && init_calls == 1);
    c = (prpc_call){0};
    assert(prpc_pack(&c, &p) == 0);
    assert(prpc_blackparrot_exchange(&binding, &p) == 0);
    assert(prpc_unpack(&c, &p, &r) == 0 && r.words[0] == 1);
    assert(prpc_blackparrot_call(&binding, &c, &r) == 0 && r.words[0] == 2);
    replay = 1;
    assert(prpc_blackparrot_call(&binding, &c, &r) == PRPC_PROTOCOL);
    assert(binding.poisoned && invokes == 2);
    c.count = 1; c.buffers[0] = (prpc_buffer){(void *)1, 8, PRPC_IN};
    assert(prpc_blackparrot_call(&binding, &c, &r) == PRPC_REVOKED);
    binding.poisoned = 0; binding.busy = 1;
    assert(prpc_blackparrot_call(&binding, &c, &r) == PRPC_BUSY);
    binding.busy = 0; replay = 0; c = (prpc_call){0};
    assert(prpc_pack(&c, &p) == 0);
    outcome = 1;
    assert(prpc_blackparrot_exchange(&binding, &p) == PRPC_NOT_STARTED && invokes == 2);
    outcome = 3;
    assert(prpc_blackparrot_exchange(&binding, &p) == PRPC_COMMITTED_FAILED);
    int before = gate_calls;
    assert(prpc_blackparrot_exchange(&binding, &p) == PRPC_REVOKED && gate_calls == before);
    binding.poisoned = 0; outcome = 2;
    assert(prpc_blackparrot_exchange(&binding, &p) == PRPC_REVOKED);
    binding.poisoned = 0; binding.busy = 1;
    assert(prpc_blackparrot_exchange(&binding, &p) == PRPC_BUSY);
    binding.busy = 0; outcome = 0; inject_failure_status = 1;
    assert(prpc_blackparrot_exchange(&binding, &p) == PRPC_PROTOCOL && binding.poisoned);
    binding.offset = SIZE_MAX;
    assert(prpc_blackparrot_exchange(&binding, &p) == PRPC_INVALID);
    assert(prpc_blackparrot_serve(&server, mailbox, sizeof(mailbox), UINT64_MAX,
                                  sizeof(p), &p) == PRPC_INVALID);
    uint64_t in[4] = {0}, out[4];
    assert(prpc_callback(&server.context, 1, in, out) == PRPC_UNSUPPORTED);
    p = (prpc_packet){.abi = PRPC_WIRE_ABI, .kind = PRPC_CLOSE};
    prpc_dispatch(&server, &p); assert(p.status == 0 && fini_calls == 1);
    prpc_dispatch(&server, &p); assert(p.status == PRPC_REVOKED && fini_calls == 1);
    puts("PASS core and BlackParrot adapter: ranges, allocator, lifecycle, precise outcomes, no retry");
}
