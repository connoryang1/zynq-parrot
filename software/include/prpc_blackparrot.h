#ifndef PRPC_BLACKPARROT_H
#define PRPC_BLACKPARROT_H
#include "prpc.h"
/* Installer owns page mapping, distinct caller/server SATP, descriptor v2,
 * stack/GP/TP, revoke and scrub. No seL4 dependency. One binding, one caller.
 * Map this mailbox only to the paired domains. Offset is relative to each
 * domain's own shared-region base; raw virtual pointers never cross the gate. */
#define PRPC_BP_STAGED 1u /* retained matched copy-path control */
#define PRPC_BP_PACKED 2u /* matched layout control; default views are 8-byte aligned */
typedef struct {
    uint64_t capability;
    void *shared;
    size_t shared_size, offset;
    int busy, poisoned;
    uint64_t sequence; /* caller-owned envelope identity, never service authority */
    unsigned flags;
    prpc_callback_fn callback;
    void *callback_cookie;
} prpc_blackparrot;
typedef struct {
    prpc_server *server;
    void *shared;
    size_t shared_size;
    prpc_packet *private_packet;
} prpc_blackparrot_server;
/* One server-private binding pointer, initialized before descriptor commit.
 * RV64 fixed entry preserves normal TP so a loader can supply real library TLS.
 * Install a private stack, valid GP, and any library-required TLS before entry. */
extern prpc_blackparrot_server *prpc_blackparrot_current;
void prpc_blackparrot_entry(void);
/* Fixed entry for services that register prpc_blackparrot_callback. */
void prpc_blackparrot_callback_entry(void);
prpc_client prpc_blackparrot_client(prpc_blackparrot *);
int prpc_blackparrot_exchange(prpc_blackparrot *, prpc_packet *);
int prpc_blackparrot_call(prpc_blackparrot *, const prpc_call *, prpc_result *);
/* Called by a fixed-entry trampoline with installed private server state and
 * private packet storage. Request must be copied privately before dispatch.
 * Install prpc_blackparrot_callback in server.context.callback to enable
 * synchronous callbacks. The caller binding authorizes each callback. */
int prpc_blackparrot_callback(void *, uint32_t, const uint64_t[4], uint64_t[4]);
int prpc_blackparrot_serve(prpc_server *, void *shared, size_t shared_size,
                         uint64_t offset, uint64_t length, prpc_packet *private_packet);
#endif
