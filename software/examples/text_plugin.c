/* An ordinary stateful C library adapter: no transport instructions. */
#include "prpc.h"
#include <ctype.h>
#ifndef PRPC_TARGET
#include <signal.h>
#include <fcntl.h>
#endif
#include <string.h>
#include <stdatomic.h>

typedef struct { uint64_t calls, seed; } text_state;
static int init(prpc_context *c, const void *config, size_t size)
{
    if (size != sizeof(uint64_t)) return 42;
    text_state *s = prpc_alloc(&c->persistent, sizeof(*s));
    if (!s) return PRPC_NOMEM;
    memcpy(&s->seed, config, size);
    if (s->seed == UINT64_MAX) return 43;
    c->state = s;
    return 0;
}
static int invoke(prpc_context *c, uint32_t method, const uint64_t in[4],
                  prpc_buffer *b, size_t n, uint64_t out[4])
{
    text_state *s = c->state;
    if (method == 0) { out[0] = s->seed; return 0; }
#ifndef PRPC_TARGET
    if (method == 9) { out[0] = fcntl((int)in[0], F_GETFD) < 0; return 0; }
#endif
    if (method == 7) { out[0] = s->calls; return 0; }
    if (method == 4) {
#ifdef PRPC_TARGET
        __asm__ volatile(".globl prpc_target_fault\nprpc_target_fault: .word 0");
#else
        uint64_t result[4];
        (void)prpc_callback(c, 12, in, result);
        raise(SIGSEGV);
#endif
        return 0;
    }
    if (method == 5) { for (;;) atomic_signal_fence(memory_order_seq_cst); }
    if (method == 6) return prpc_alloc(&c->scratch, SIZE_MAX) ? 99 : PRPC_NOMEM;
    if (method == 2) return prpc_callback(c, 12, in, out);
    if (method == 8) {
        for (unsigned i = 0; i <= PRPC_CALLBACK_LIMIT; i++) {
            int rc = prpc_callback(c, 12, in, out);
            if (rc) return rc;
        }
        return 99;
    }
    if (method != 1 && method != 3) return PRPC_UNSUPPORTED;
    if (n != 2 || b[0].flags != PRPC_IN || b[1].flags != PRPC_OUT ||
        b[0].size != b[1].size) return PRPC_INVALID;
    unsigned char *temp = prpc_alloc(&c->scratch, b[0].size ? b[0].size : 1);
    if (!temp) return PRPC_NOMEM;
    uint64_t hash = s->seed;
    for (size_t i = 0; i < b[0].size; i++) {
        temp[i] = (unsigned char)toupper(((unsigned char *)b[0].data)[i]);
        hash = hash * 33 + temp[i];
    }
    memcpy(b[1].data, temp, b[1].size);
    out[0] = hash;
    out[1] = ++s->calls;
    return method == 3 ? 77 : 0;
}
static void fini(prpc_context *c)
{
    uint64_t in[4] = {((text_state *)c->state)->calls}, out[4];
    (void)prpc_callback(c, 99, in, out);
}
const prpc_plugin prpc_plugin_v1 = {PRPC_ABI, init, invoke, fini};
