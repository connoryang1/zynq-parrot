#include "prpc_blackparrot.h"
#include <string.h>
#if defined(__riscv) && __riscv_xlen == 64
_Static_assert(offsetof(prpc_blackparrot_server, private_packet) == 24, "entry layout");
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
    register uint64_t a2 __asm__("a2") = PRPC_ABI;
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
static int range(size_t size, uint64_t offset, uint64_t length)
{
    return offset <= size && length <= size - (size_t)offset;
}
int prpc_blackparrot_exchange(prpc_blackparrot *b, prpc_packet *p)
{
    if (!b || !p || !b->shared || !b->capability || !prpc_packet_valid(p) ||
        !range(b->shared_size, b->offset, prpc_packet_size(p))) return PRPC_INVALID;
    if (b->busy) return PRPC_BUSY;
    if (b->poisoned) return PRPC_REVOKED;
    b->busy = 1;
    if (b->sequence == UINT64_MAX) {
        b->busy = 0;
        b->poisoned = 1;
        return PRPC_REVOKED;
    }
    uint64_t seq = ++b->sequence, reply = 0, meta = 0;
    p->sequence = seq;
    uint32_t kind = p->kind;
    size_t length = prpc_packet_size(p);
    memcpy((unsigned char *)b->shared + b->offset, p, length);
    uint64_t outcome = prpc_test_gate(b->capability, b->offset, length, &reply, &meta);
    int rc;
    if (outcome == 1) rc = PRPC_NOT_STARTED;
    else if (outcome == 2) { b->poisoned = 1; rc = PRPC_REVOKED; }
    else if (outcome != 0) { b->poisoned = 1; rc = PRPC_COMMITTED_FAILED; }
    else if (reply || meta != 1) { b->poisoned = 1; rc = PRPC_PROTOCOL; }
    else {
        memcpy(p, (unsigned char *)b->shared + b->offset, length);
        if (!prpc_packet_valid(p) || prpc_packet_size(p) != length || p->sequence != seq || p->kind != kind ||
            (p->status != PRPC_OK && p->status != PRPC_INVALID &&
             p->status != PRPC_BUSY && p->status != PRPC_REVOKED)) {
            b->poisoned = 1; rc = PRPC_PROTOCOL;
        } else {
            rc = p->status;
            if (rc == PRPC_REVOKED) b->poisoned = 1;
        }
    }
    b->busy = 0;
    return rc;
}
int prpc_blackparrot_serve(prpc_server *s, void *shared, size_t size,
                         uint64_t offset, uint64_t length, prpc_packet *p)
{
    if (!s || !shared || !p || length < offsetof(prpc_packet, data) ||
        length > sizeof(*p) || !range(size, offset, length))
        return PRPC_INVALID;
    memcpy(p, (unsigned char *)shared + offset, (size_t)length);
    if (!prpc_packet_valid(p) || prpc_packet_size(p) != length) return PRPC_INVALID;
    /* A server owns these fields; never resolve service pointers from wire data. */
    s->context.callback = NULL;
    s->context.callback_cookie = NULL;
    prpc_dispatch(s, p);
    if (!prpc_packet_valid(p) || prpc_packet_size(p) != length) return PRPC_PROTOCOL;
    memcpy((unsigned char *)shared + offset, p, (size_t)length);
    return PRPC_OK;
}

int prpc_blackparrot_call(prpc_blackparrot *b, const prpc_call *c, prpc_result *r)
{
    if (r) memset(r, 0, sizeof(*r));
    if (!b || !c || !r) return PRPC_INVALID;
    if (b->busy) return PRPC_BUSY;
    if (b->poisoned) return PRPC_REVOKED;
    prpc_call original = *c;
    prpc_packet p;
    int rc = prpc_pack(&original, &p);
    if (rc) return rc;
    rc = prpc_blackparrot_exchange(b, &p);
    if (!rc) {
        rc = prpc_unpack(&original, &p, r);
        if (rc) b->poisoned = 1;
    }
    return rc;
}
