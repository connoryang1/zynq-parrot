#include "prpc_blackparrot.h"
#include <assert.h>
#include <stdalign.h>
#include <stdio.h>
#include <string.h>

static alignas(max_align_t) unsigned char region[sizeof(prpc_packet) + 256];
static alignas(max_align_t) unsigned char scratch[128];
static prpc_server server;
static size_t active_offset, last_request, last_reply;
static unsigned calls, mutation;
static int invoke(prpc_context *ctx, uint32_t method, const uint64_t in[4],
                  prpc_buffer *b, size_t n, uint64_t out[4])
{
    (void)in;
    assert(prpc_alloc(&ctx->scratch, 7));
    if (method == 9) { out[0] = n ? *(unsigned char *)b[0].data : 0x5a; return 0; }
    if (method == 10) {
        assert(n == 3);
        for (size_t i = 0; i < n; i++) assert(!((uintptr_t)b[i].data & 7));
        uint64_t value;
        memcpy(&value, b[1].data, sizeof(value));
        value += *(const unsigned char *)b[0].data;
        memcpy(b[2].data, &value, sizeof(value));
        return 0;
    }
    assert(n == 4);
    out[0] = 0xcafe;
    memset(b[0].data, 0x99, b[0].size); /* IN is private copy, not hardware RO. */
    memcpy(b[1].data, "abc", 3); b[1].size = 3;
    memcpy(b[2].data, "XY", 2); b[2].size = 2;
    b[3].size = 0;
    if (method == 2) return 77;
    if (method == 3) b[1].size = 9;
    if (method == 4) b[1].data = b[0].data;
    if (method == 5) b[1].flags = PRPC_IN;
    if (method == 6) b[0].size--;
    if (method == 7) { b[1].size = b[2].size = 0; }
    if (method == 8) {
        prpc_packet *packet = (void *)((unsigned char *)b[0].data - offsetof(prpc_packet, data));
        packet->count = UINT32_MAX; packet->used = UINT32_MAX;
        packet->sequence = 999; packet->method = 999;
        memset(packet->spans, 0xff, sizeof(packet->spans));
    }
    return 0;
}
static const prpc_plugin plugin = {PRPC_ABI, NULL, invoke, NULL};
uint64_t prpc_test_gate(uint64_t token, uint64_t offset, uint64_t length,
                        uint64_t *reply, uint64_t *meta)
{
    assert(token == 1 && offset == active_offset);
    calls++; last_request = (size_t)length;
    prpc_packet p;
    int rc = prpc_blackparrot_serve(&server, region, sizeof(region), offset, length, &p);
    *reply = rc ? UINT64_MAX : prpc_packet_size(&p);
    *meta = 1;
    if (!rc && mutation) {
        if (mutation == 1) p.sequence--;
        if (mutation == 2) p.method++;
        if (mutation == 3) p.spans[3].flags = PRPC_IN;
        if (mutation == 4) {
            p.spans[1].size = 9;
            uint32_t next = 0;
            for (unsigned i = 0; i < p.count; i++) {
                p.spans[i].offset = next; next += p.spans[i].size;
            }
            p.used = next;
            memset(p.data, 0x77, next);
            *reply = prpc_packet_size(&p);
        }
        if (mutation == 5) (*reply)++;
        if (mutation == 6) *reply = 0;
        if (mutation == 7) p.abi = 1;
        memcpy(region + offset, &p, prpc_packet_size(&p));
    }
    last_reply = (size_t)*reply;
    return 0;
}
static void setup(prpc_blackparrot *b, unsigned flags, size_t offset)
{
    memset(region, 0xa5, sizeof(region));
    server = (prpc_server){.plugin = &plugin, .state = 1,
        .context = {.scratch = {scratch, sizeof(scratch), 0}}};
    *b = (prpc_blackparrot){.capability = 1, .shared = region,
        .shared_size = sizeof(region), .offset = offset, .flags = flags};
    active_offset = offset; mutation = 0;
}
int main(void)
{
    unsigned char input[7], output[8], inout[6], empty[4];
    prpc_call call = {.method = 1, .count = 4, .buffers = {
        {input, sizeof(input), PRPC_IN}, {output, sizeof(output), PRPC_OUT},
        {inout, sizeof(inout), PRPC_IN | PRPC_OUT}, {empty, sizeof(empty), PRPC_OUT}}};
    prpc_blackparrot b;
    prpc_result result;
    for (unsigned mode = 0; mode < 5; mode++) {
        unsigned flags = mode == 1 || mode == 4 ? PRPC_BP_STAGED : 0;
        if (mode >= 3) flags |= PRPC_BP_PACKED;
        setup(&b, flags, mode == 2 ? 1 : 0);
        memset(input, 0x12, sizeof(input)); memset(output, 0xa5, sizeof(output));
        memset(inout, 0xa5, sizeof(inout)); memset(empty, 0xa5, sizeof(empty));
        assert(prpc_blackparrot_call(&b, &call, &result) == 0);
        assert(result.words[0] == 0xcafe && result.sizes[0] == 0 && result.sizes[1] == 3 &&
               result.sizes[2] == 2 && result.sizes[3] == 0);
        assert(!memcmp(output, "abc", 3) && !memcmp(inout, "XY", 2));
        for (size_t i = 0; i < sizeof(input); i++) assert(input[i] == 0x12);
        for (size_t i = 3; i < sizeof(output); i++) assert(output[i] == 0xa5);
        for (size_t i = 2; i < sizeof(inout); i++) assert(inout[i] == 0xa5);
        for (size_t i = 0; i < sizeof(empty); i++) assert(empty[i] == 0xa5);
        assert(last_request == offsetof(prpc_packet, data) + (mode >= 3 ? 25 : 28));
        assert(last_reply == offsetof(prpc_packet, data) + (mode >= 3 ? 5 : 10));
        assert(server.context.scratch.used == 0);
        for (unsigned method = 2; method <= 8; method++) {
            call.method = method;
            memset(output, 0xa5, sizeof(output));
            int rc = prpc_blackparrot_call(&b, &call, &result);
            if (method >= 3 && method <= 6) {
                assert(rc == PRPC_PROTOCOL && b.poisoned);
                for (size_t i = 0; i < sizeof(output); i++) assert(output[i] == 0xa5);
                assert(server.context.scratch.used == 0);
                setup(&b, flags, mode == 2 ? 1 : 0);
            } else {
                assert(rc == 0);
                if (method == 2) {
                    assert(result.service_status == 77);
                    for (unsigned i = 0; i < 4; i++) assert(!result.sizes[i]);
                    for (size_t i = 0; i < sizeof(output); i++) assert(output[i] == 0xa5);
                } else if (method == 7) assert(last_reply == offsetof(prpc_packet, data));
                else assert(result.words[0] == 0xcafe && result.sizes[1] == 3);
            }
        }
    }
    call.method = 1;
    for (mutation = 1; mutation <= 7; ) {
        unsigned selected = mutation;
        setup(&b, 0, 0); mutation = selected;
        memset(output, 0xa5, sizeof(output)); memset(inout, 0xa5, sizeof(inout));
        assert(prpc_blackparrot_call(&b, &call, &result) == PRPC_PROTOCOL && b.poisoned);
        for (size_t i = 0; i < sizeof(output); i++) assert(output[i] == 0xa5);
        for (size_t i = 0; i < sizeof(inout); i++) assert(inout[i] == 0xa5);
        mutation = selected + 1;
    }
    setup(&b, 0, 0);
    region[8] = 0x6d;
    call = (prpc_call){.method = 9, .count = 1, .buffers = {{region + 8, 1, PRPC_IN}}};
    assert(prpc_blackparrot_call(&b, &call, &result) == 0 && result.words[0] == 0x6d);
    setup(&b, 0, 0);
    call = (prpc_call){.method = 9};
    prpc_result *shared_result = (void *)(region + 8);
    assert(prpc_blackparrot_call(&b, &call, shared_result) == 0 && shared_result->words[0] == 0x5a);
    memset(&result, 0x55, sizeof(result));
    call = (prpc_call){.count = 1, .buffers = {{&result, 8, PRPC_OUT}}};
    unsigned before = calls;
    assert(prpc_blackparrot_call(&b, &call, &result) == PRPC_INVALID && calls == before);
    assert(((unsigned char *)&result)[0] == 0x55);
    setup(&b, 0, 0);
    unsigned char unaligned[9] = {0}; uint64_t value = UINT64_C(0x123456789abcdef0), decoded = 0;
    memcpy(unaligned + 1, &value, sizeof(value)); input[0] = 7;
    call = (prpc_call){.method = 10, .count = 3, .buffers = {
        {input, 3, PRPC_IN}, {unaligned + 1, 8, PRPC_IN}, {&decoded, 8, PRPC_OUT}}};
    assert(!prpc_blackparrot_call(&b, &call, &result) && decoded == value + 7);
    prpc_packet packet; memset(&packet, 0xa5, sizeof(packet));
    assert(!prpc_pack(&call, &packet));
    for (unsigned i = 3; i < 8; i++) assert(packet.data[i] == 0);
    static unsigned char maximum[PRPC_DATA_SIZE];
    call = (prpc_call){.count = 2, .buffers = {
        {maximum, PRPC_DATA_SIZE - 1, PRPC_IN}, {input, 1, PRPC_IN}}};
    assert(prpc_pack(&call, &packet) == PRPC_INVALID); /* alignment counts toward the bound */
    call.count = 1; call.buffers[0].size = PRPC_DATA_SIZE;
    assert(!prpc_pack(&call, &packet));
    puts("PASS output views: short prefixes, no IN echo, aligned/packed layouts, alias fallback and completion checks");
}
