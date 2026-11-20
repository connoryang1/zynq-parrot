#include "prpc.h"
#include <string.h>
#include <stdalign.h>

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

int prpc_packet_valid(const prpc_packet *p)
{
    if (!p || p->abi != PRPC_ABI || p->count > PRPC_MAX_BUFFERS ||
        p->used > PRPC_DATA_SIZE || p->reserved) return 0;
    size_t next = 0;
    for (unsigned i = 0; i < p->count; i++) {
        const prpc_span *s = &p->spans[i];
        if (!s->flags || (s->flags & ~(PRPC_IN | PRPC_OUT)) ||
            s->offset != next || s->offset > p->used ||
            s->size > p->used - s->offset) return 0;
        next += s->size;
    }
    return p->kind == PRPC_INIT ? p->count == 0 : next == p->used;
}

int prpc_pack(const prpc_call *c, prpc_packet *p)
{
    if (!c || !p || c->count > PRPC_MAX_BUFFERS) return PRPC_INVALID;
    memset(p, 0, offsetof(prpc_packet, data));
    p->abi = PRPC_ABI;
    p->kind = PRPC_INVOKE;
    p->method = c->method;
    memcpy(p->words, c->words, sizeof(p->words));
    p->count = (uint32_t)c->count;
    for (unsigned i = 0; i < c->count; i++) {
        const prpc_buffer *b = &c->buffers[i];
        if ((!b->data && b->size) || !b->flags ||
            (b->flags & ~(PRPC_IN | PRPC_OUT)) ||
            b->size > PRPC_DATA_SIZE - p->used) return PRPC_INVALID;
        /* Reject overlapping caller ranges so copy-out order is unambiguous. */
        uintptr_t start = (uintptr_t)b->data;
        if (b->size > UINTPTR_MAX - start) return PRPC_INVALID;
        for (unsigned j = 0; j < i; j++) {
            uintptr_t other = (uintptr_t)c->buffers[j].data;
            if (b->size && c->buffers[j].size &&
                start < other + c->buffers[j].size && other < start + b->size)
                return PRPC_INVALID;
        }
        p->spans[i] = (prpc_span){p->used, (uint32_t)b->size, b->flags};
        if ((b->flags & PRPC_IN) && b->size)
            memcpy(p->data + p->used, b->data, b->size);
        else if (b->size) memset(p->data + p->used, 0, b->size);
        p->used += (uint32_t)b->size;
    }
    return PRPC_OK;
}

int prpc_unpack(const prpc_call *c, const prpc_packet *p, prpc_result *r)
{
    if (!c || !r || !prpc_packet_valid(p) || p->kind != PRPC_INVOKE ||
        p->method != c->method || p->count != c->count || p->status != PRPC_OK)
        return PRPC_PROTOCOL;
    /* Validate every destination before publishing any output. The caller's
     * original descriptors, rather than service-provided offsets, authorize it. */
    for (unsigned i = 0; i < c->count; i++)
        if ((!c->buffers[i].data && c->buffers[i].size) ||
            p->spans[i].size != c->buffers[i].size ||
            p->spans[i].flags != c->buffers[i].flags) return PRPC_PROTOCOL;
    r->service_status = p->service_status;
    memcpy(r->words, p->words, sizeof(r->words));
    if (!r->service_status)
        for (unsigned i = 0; i < c->count; i++)
            if ((c->buffers[i].flags & PRPC_OUT) && c->buffers[i].size)
                memcpy(c->buffers[i].data, p->data + p->spans[i].offset,
                       c->buffers[i].size);
    return PRPC_OK;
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
        prpc_buffer buffers[PRPC_MAX_BUFFERS];
        for (unsigned i = 0; i < p->count; i++)
            buffers[i] = (prpc_buffer){p->data + p->spans[i].offset,
                                      p->spans[i].size, p->spans[i].flags};
        uint64_t result[4] = {0};
        p->service_status = s->plugin->invoke(&s->context, p->method,
            p->words, buffers, p->count, result);
        memcpy(p->words, result, sizeof(result));
    } else return;
    if (s->context.scratch.base)
        memset(s->context.scratch.base, 0, s->context.scratch.used);
    s->context.scratch.used = 0;
    p->status = PRPC_OK;
}
