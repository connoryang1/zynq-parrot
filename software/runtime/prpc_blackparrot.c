#include "prpc_blackparrot.h"
#include "prpc_internal.h"
#include <stdalign.h>
#include <string.h>
#if defined(__riscv) && __riscv_xlen == 64
_Static_assert(offsetof(prpc_blackparrot_server, private_packet) == 24, "entry layout");
_Static_assert(offsetof(prpc_packet, used) == 64 && offsetof(prpc_packet, data) == 120,
               "entry acknowledgement layout");
#endif

#ifndef PRPC_BLACKPARROT_EXTERNAL_BINDING
prpc_blackparrot_server *prpc_blackparrot_current;
#endif

#ifdef PRPC_BP_TEST
extern uint64_t prpc_test_gate(uint64_t, uint64_t, uint64_t, uint64_t *, uint64_t *);
#else
static uint64_t prpc_test_gate(uint64_t token, uint64_t offset, uint64_t size,
                               uint64_t *reply, uint64_t *meta)
{
    register uint64_t a0 __asm__("a0") = offset;
    register uint64_t a1 __asm__("a1") = size;
    register uint64_t a2 __asm__("a2") = PRPC_WIRE_ABI;
    register uint64_t a3 __asm__("a3") = 0;
    register uint64_t a4 __asm__("a4") = token;
    register uint64_t a5 __asm__("a5") = 4;
    __asm__ volatile("csrrw %4, 0x808, %4"
        : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a4), "+r"(a5)
        : : "memory");
    *reply = a0;
    *meta = a5;
    return a4;
}
#endif
static unsigned char *mailbox(prpc_blackparrot *b, size_t length)
{
    uintptr_t base = (uintptr_t)b->shared;
    if (!base || !b->capability || b->offset > b->shared_size ||
        length > b->shared_size - b->offset || b->offset > UINTPTR_MAX - base ||
        length > UINTPTR_MAX - (base + b->offset)) return NULL;
    return (unsigned char *)(base + b->offset);
}
static int begin(prpc_blackparrot *b)
{
    if (b->busy) return PRPC_BUSY;
    if (b->poisoned) return PRPC_REVOKED;
    if (b->sequence == UINT64_MAX) { b->poisoned = 1; return PRPC_REVOKED; }
    b->sequence++;
    b->busy = 1;
    return PRPC_OK;
}
/* Only the architectural outcome proves NOT_STARTED. A service-provided
 * envelope cannot grant retry authority. Header is always a private snapshot. */
static int complete(prpc_blackparrot *b, unsigned char *shared, size_t capacity,
                    uint32_t kind, prpc_header *header)
{
    uint64_t reply = 0, meta = 0;
    uint64_t outcome = prpc_test_gate(b->capability, b->offset, capacity, &reply, &meta);
    if (outcome == 1) return PRPC_NOT_STARTED;
    if (outcome == 2) { b->poisoned = 1; return PRPC_REVOKED; }
    if (outcome) { b->poisoned = 1; return PRPC_COMMITTED_FAILED; }
    if (meta != 1 || reply < offsetof(prpc_packet, data) || reply > capacity)
        goto malformed;
    memcpy(header, shared, sizeof(*header));
    if (!prpc_header_valid(header) || sizeof(*header) + header->used != reply ||
        header->sequence != b->sequence || header->kind != kind ||
        (header->status != PRPC_OK && header->status != PRPC_INVALID &&
         header->status != PRPC_BUSY && header->status != PRPC_REVOKED)) goto malformed;
    if (header->status == PRPC_REVOKED) b->poisoned = 1;
    return header->status;
malformed:
    b->poisoned = 1;
    return PRPC_PROTOCOL;
}
int prpc_blackparrot_exchange(prpc_blackparrot *b, prpc_packet *p)
{
    if (!b || !p || !prpc_packet_valid(p)) return PRPC_INVALID;
    const size_t length = prpc_packet_size(p);
    unsigned char *shared = mailbox(b, length);
    if (!shared) return PRPC_INVALID;
    int rc = begin(b);
    if (rc) return rc;
    p->sequence = b->sequence;
    uint32_t kind = p->kind;
    memcpy(shared, p, length);
    rc = complete(b, shared, length, kind, &p->header);
    if (!rc && p->used) memcpy(p->data, shared + offsetof(prpc_packet, data), p->used);
    b->busy = 0;
    return rc;
}
int prpc_blackparrot_serve(prpc_server *s, void *shared, size_t size,
                         uint64_t offset, uint64_t length, prpc_packet *p)
{
    if (!s || !shared || !p || length < offsetof(prpc_packet, data) ||
        length > sizeof(*p) || offset > size || length > size - (size_t)offset)
        return PRPC_INVALID;
    memcpy(p, (unsigned char *)shared + offset, (size_t)length);
    if (!prpc_packet_valid(p) || prpc_packet_size(p) != length) return PRPC_INVALID;
    s->context.callback = NULL;
    s->context.callback_cookie = NULL;
    prpc_dispatch(s, p);
    if (!prpc_packet_valid(p) || prpc_packet_size(p) > length) return PRPC_PROTOCOL;
    memcpy((unsigned char *)shared + offset, p, prpc_packet_size(p));
    return PRPC_OK;
}
static int overlap(uintptr_t a, size_t an, uintptr_t b, size_t bn)
{
    return an && bn && a < b + bn && b < a + an;
}
/* Keep the capacity-sized compatibility buffer off the common caller stack. */
#if defined(__GNUC__)
__attribute__((noinline))
#endif
static int staged_call(prpc_blackparrot *b, const prpc_call *request, prpc_result *result)
{
    prpc_packet packet;
    prpc_pack_validated_layout(request, &packet,
                               b->flags & PRPC_BP_PACKED ? PRPC_LAYOUT_PACKED : 0);
    int rc = prpc_blackparrot_exchange(b, &packet);
    return rc ? rc : prpc_unpack(request, &packet, result);
}
int prpc_blackparrot_call(prpc_blackparrot *b, const prpc_call *c, prpc_result *r)
{
    if (!b || !c || !r) return PRPC_INVALID;
    if (b->busy || b->poisoned) {
        memset(r, 0, sizeof(*r));
        return b->busy ? PRPC_BUSY : PRPC_REVOKED;
    }
    prpc_call original = *c;
    size_t used;
    unsigned layout = b->flags & PRPC_BP_PACKED ? PRPC_LAYOUT_PACKED : 0;
    if (prpc_call_validate_layout(&original, &used, layout) || !prpc_result_disjoint(&original, r))
        return PRPC_INVALID;
    memset(r, 0, sizeof(*r));
    size_t length = offsetof(prpc_packet, data) + used;
    unsigned char *shared = mailbox(b, length);
    if (!shared) return PRPC_INVALID;
    int staged = (b->flags & PRPC_BP_STAGED) || (uintptr_t)shared % alignof(prpc_packet) ||
        overlap((uintptr_t)r, sizeof(*r), (uintptr_t)shared, length);
    for (unsigned i = 0; i < original.count; i++)
        staged |= overlap((uintptr_t)original.buffers[i].data, original.buffers[i].size,
                           (uintptr_t)shared, length);
    prpc_header private_header;
    int rc;
    if (staged) {
        rc = staged_call(b, &original, r);
    } else {
        /* Single-pair ownership: peer cannot execute while caller validates or
         * publishes. Keep saved descriptors and reply header in private memory. */
        rc = begin(b);
        if (rc) return rc;
        prpc_pack_validated_layout(&original, (prpc_packet *)shared, layout);
        ((prpc_packet *)shared)->sequence = b->sequence;
        rc = complete(b, shared, length, PRPC_INVOKE, &private_header);
        if (!rc) rc = prpc_decode(&original, &private_header,
                                   shared + offsetof(prpc_packet, data), r);
        b->busy = 0;
    }
    if (rc == PRPC_PROTOCOL) b->poisoned = 1;
    return rc;
}

static int client_call(void *cookie, const prpc_call *call, prpc_result *result)
{ return prpc_blackparrot_call(cookie, call, result); }
prpc_client prpc_blackparrot_client(prpc_blackparrot *binding)
{ return (prpc_client){binding, client_call}; }
