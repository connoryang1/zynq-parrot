#include "prpc.h"
#include "prpc_internal.h"
#include <string.h>
#include <stdalign.h>
_Static_assert(offsetof(prpc_packet, data) % PRPC_BUFFER_ALIGNMENT == 0,
               "packet payload must preserve view alignment");

int prpc_invoke(const prpc_client *client, uint32_t method, const uint64_t words[4],
                const prpc_buffer *buffers, size_t count, prpc_result *result)
{
    if (!client || !client->call || !result || count > PRPC_MAX_BUFFERS ||
        (count && !buffers)) return PRPC_INVALID;
    prpc_call request = {.method = method, .count = count};
    if (words) memcpy(request.words, words, sizeof(request.words));
    if (count) memcpy(request.buffers, buffers, count * sizeof(*buffers));
    return client->call(client->cookie, &request, result);
}

void *prpc_alloc(prpc_arena *a, size_t n)
{
    const size_t alignment = alignof(max_align_t);
    if (!a || !a->base || (uintptr_t)a->base % alignment || !n || a->used > a->size ||
        a->used > SIZE_MAX - (alignment - 1)) return NULL;
    size_t start = (a->used + alignment - 1) & ~(alignment - 1);
    if (start > a->size || n > a->size - start) return NULL;
    void *p = a->base + start;
    memset(p, 0, n);
    a->used = start + n;
    return p;
}

int prpc_callback(prpc_context *c, uint32_t op, const uint64_t in[4], uint64_t out[4])
{
    if (!c || !in || !out) return PRPC_INVALID;
    uint64_t input[4];
    memcpy(input, in, sizeof(input));
    memset(out, 0, 4 * sizeof(*out));
    if (!c->callback) return PRPC_UNSUPPORTED;
    if (c->callbacks >= PRPC_CALLBACK_LIMIT) return PRPC_UNSUPPORTED;
    c->callbacks++;
    return c->callback(c->callback_cookie, op, input, out);
}

size_t prpc_packet_size(const prpc_packet *p)
{
    return offsetof(prpc_packet, data) + p->used;
}

int prpc_header_valid(const prpc_header *p)
{
    if (!p || p->abi != PRPC_WIRE_ABI || p->count > PRPC_MAX_BUFFERS ||
        p->used > PRPC_DATA_SIZE || (p->reserved & ~PRPC_LAYOUT_PACKED)) return 0;
    size_t next = 0;
    for (unsigned i = 0; i < p->count; i++) {
        const prpc_span *s = &p->spans[i];
        next = prpc_span_start(next, p->reserved, s->size);
        if (!s->flags || (s->flags & ~(PRPC_IN | PRPC_OUT)) ||
            s->offset != next || s->offset > p->used ||
            s->size > p->used - s->offset) return 0;
        next += s->size;
    }
    return p->kind == PRPC_INIT ? p->count == 0 : next == p->used;
}

int prpc_packet_valid(const prpc_packet *p)
{ return p && prpc_header_valid(&p->header); }

int prpc_call_validate_layout(const prpc_call *c, size_t *used, unsigned layout)
{
    if (!c || c->count > PRPC_MAX_BUFFERS) return PRPC_INVALID;
    size_t total = 0;
    for (unsigned i = 0; i < c->count; i++) {
        const prpc_buffer *b = &c->buffers[i];
        total = prpc_span_start(total, layout, b->size);
        uintptr_t start = (uintptr_t)b->data;
        if ((!b->data && b->size) || !b->flags ||
            (b->flags & ~(PRPC_IN | PRPC_OUT)) || b->size > PRPC_DATA_SIZE - total ||
            b->size > UINTPTR_MAX - start) return PRPC_INVALID;
        for (unsigned j = 0; j < i; j++) {
            uintptr_t other = (uintptr_t)c->buffers[j].data;
            if (b->size && c->buffers[j].size &&
                start < other + c->buffers[j].size && other < start + b->size)
                return PRPC_INVALID;
        }
        total += b->size;
    }
    if (used) *used = total;
    return PRPC_OK;
}

int prpc_call_validate(const prpc_call *c, size_t *used)
{ return prpc_call_validate_layout(c, used, 0); }

int prpc_result_disjoint(const prpc_call *c, const prpc_result *r)
{
    uintptr_t start = (uintptr_t)r;
    if (!r || sizeof(*r) > UINTPTR_MAX - start) return 0;
    for (unsigned i = 0; i < c->count; i++) {
        uintptr_t other = (uintptr_t)c->buffers[i].data;
        if (c->buffers[i].size && start < other + c->buffers[i].size &&
            other < start + sizeof(*r)) return 0;
    }
    return 1;
}

void prpc_pack_validated_layout(const prpc_call *c, prpc_packet *p, unsigned layout)
{
    memset(p, 0, offsetof(prpc_packet, data));
    p->abi = PRPC_WIRE_ABI;
    p->kind = PRPC_INVOKE;
    p->method = c->method;
    memcpy(p->words, c->words, sizeof(p->words));
    p->count = (uint32_t)c->count;
    p->reserved = layout;
    for (unsigned i = 0; i < c->count; i++) {
        const prpc_buffer *b = &c->buffers[i];
        size_t next = prpc_span_start(p->used, layout, b->size);
        memset(p->data + p->used, 0, next - p->used);
        p->used = (uint32_t)next;
        p->spans[i] = (prpc_span){p->used, (uint32_t)b->size, b->flags};
        if ((b->flags & PRPC_IN) && b->size)
            memcpy(p->data + p->used, b->data, b->size);
        else if (b->size) memset(p->data + p->used, 0, b->size);
        p->used += (uint32_t)b->size;
    }
}

void prpc_pack_validated(const prpc_call *c, prpc_packet *p)
{ prpc_pack_validated_layout(c, p, 0); }

int prpc_pack(const prpc_call *c, prpc_packet *p)
{
    if (!p) return PRPC_INVALID;
    int status = prpc_call_validate(c, NULL);
    if (status) return status;
    prpc_pack_validated(c, p);
    return PRPC_OK;
}

int prpc_decode(const prpc_call *c, const prpc_header *p, const void *payload,
                 prpc_result *r)
{
    if (!c || !r || !prpc_header_valid(p) || p->kind != PRPC_INVOKE ||
        p->method != c->method || p->count != c->count || p->status != PRPC_OK)
        return PRPC_PROTOCOL;
    /* All spans must pass before publishing any caller-private byte. */
    for (unsigned i = 0; i < c->count; i++) {
        const prpc_buffer *b = &c->buffers[i];
        const prpc_span *span = &p->spans[i];
        if ((!b->data && b->size) || span->flags != b->flags ||
            span->size > b->size || (!(b->flags & PRPC_OUT) && span->size) ||
            (p->service_status && span->size)) return PRPC_PROTOCOL;
    }
    if (p->used && !payload) return PRPC_PROTOCOL;
    r->service_status = p->service_status;
    memcpy(r->words, p->words, sizeof(r->words));
    memset(r->sizes, 0, sizeof(r->sizes));
    if (!r->service_status)
        for (unsigned i = 0; i < c->count; i++) {
            if ((c->buffers[i].flags & PRPC_OUT) && p->spans[i].size)
                memcpy(c->buffers[i].data,
                       (const unsigned char *)payload + p->spans[i].offset,
                       p->spans[i].size);
            if (c->buffers[i].flags & PRPC_OUT) r->sizes[i] = p->spans[i].size;
        }
    return PRPC_OK;
}

int prpc_unpack(const prpc_call *c, const prpc_packet *p, prpc_result *r)
{
    return prpc_decode(c, p ? &p->header : NULL, p ? p->data : NULL, r);
}

void prpc_dispatch(prpc_server *s, prpc_packet *p)
{
    if (!s || !p) return;
    p->status = PRPC_INVALID;
    p->service_status = 0;
    if (!prpc_packet_valid(p) || !s->plugin || s->plugin->abi != PRPC_ABI ||
        !s->plugin->invoke) return;
    s->context.callbacks = 0;
    s->context.scratch.used = 0;
    if (p->kind == PRPC_INIT) {
        if (s->state) { p->status = PRPC_BUSY; return; }
        s->state = 2;
        p->service_status = s->plugin->init ?
            s->plugin->init(&s->context, p->data, p->used) : 0;
        if (!p->service_status) s->state = 1;
    } else if (p->kind == PRPC_CLOSE) {
        if (s->state != 1) { p->status = PRPC_REVOKED; return; }
        s->state = 2;
        if (s->plugin->fini) s->plugin->fini(&s->context);
        if (s->context.persistent.base)
            memset(s->context.persistent.base, 0, s->context.persistent.used);
        s->context.persistent.used = 0;
        s->context.state = NULL;
    } else if (p->kind == PRPC_INVOKE) {
        if (s->state != 1) { p->status = PRPC_REVOKED; return; }
        const unsigned count = p->count;
        const uint32_t method = p->method;
        const uint64_t sequence = p->sequence;
        const unsigned layout = p->reserved;
        prpc_span original[PRPC_MAX_BUFFERS];
        prpc_buffer buffers[PRPC_MAX_BUFFERS];
        for (unsigned i = 0; i < count; i++) {
            original[i] = p->spans[i];
            buffers[i] = (prpc_buffer){p->data + original[i].offset,
                                       original[i].size, original[i].flags};
        }
        uint64_t result[4] = {0};
        const int service_status = s->plugin->invoke(&s->context, method,
            p->words, buffers, count, result);
        /* A well-behaved wrapper can shorten OUT views. Save request bounds
         * before invoke and validate every view before compacting any payload.
         * This is not a boundary against a malicious service in the same domain. */
        for (unsigned i = 0; i < count; i++)
            if (buffers[i].data != p->data + original[i].offset ||
                buffers[i].flags != original[i].flags ||
                buffers[i].size > original[i].size ||
                (!(original[i].flags & PRPC_OUT) && buffers[i].size != original[i].size)) {
                p->status = PRPC_PROTOCOL;
                goto cleanup;
            }
        uint32_t next = 0;
        for (unsigned i = 0; i < count; i++) {
            uint32_t n = !service_status && (original[i].flags & PRPC_OUT) ?
                          (uint32_t)buffers[i].size : 0;
            uint32_t aligned = (uint32_t)prpc_span_start(next, layout, n);
            memset(p->data + next, 0, aligned - next);
            next = aligned;
            if (n && next != original[i].offset)
                memmove(p->data + next, p->data + original[i].offset, n);
            p->spans[i] = (prpc_span){next, n, original[i].flags};
            next += n;
        }
        p->abi = PRPC_WIRE_ABI;
        p->kind = PRPC_INVOKE;
        p->method = method;
        p->count = count;
        p->sequence = sequence;
        p->used = next;
        p->reserved = layout;
        p->service_status = service_status;
        memcpy(p->words, result, sizeof(result));
    } else return;
    p->status = PRPC_OK;
cleanup:
    if (s->context.scratch.base)
        memset(s->context.scratch.base, 0, s->context.scratch.used);
    s->context.scratch.used = 0;
}
