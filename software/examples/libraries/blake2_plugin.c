/* Incremental and one-shot unkeyed hashing share the same isolated state. */
#include "prpc.h"
#include "../../vendor/blake2/blake2.h"
static int init(prpc_context *ctx, const void *config, size_t size)
{
    (void)config;
    if (size) return PRPC_INVALID;
    ctx->state = prpc_alloc(&ctx->persistent, sizeof(blake2s_state));
    return ctx->state ? blake2s_init(ctx->state, 32) : PRPC_NOMEM;
}
static int invoke(prpc_context *ctx, uint32_t method, const uint64_t words[4],
                  prpc_buffer *buffers, size_t count, uint64_t result[4])
{
    (void)words;
    int rc;
    if (method == 0 && !count) rc = blake2s_init(ctx->state, 32);
    else if (method == 1 && count == 1 && buffers[0].flags == PRPC_IN)
        rc = blake2s_update(ctx->state, buffers[0].data, buffers[0].size);
    else if (method == 2 && count == 1 && buffers[0].flags == PRPC_OUT && buffers[0].size >= 32) {
        rc = blake2s_final(ctx->state, buffers[0].data, 32);
        buffers[0].size = rc ? 0 : 32;
    } else if (method == 3 && count == 2 && buffers[0].flags == PRPC_IN &&
               buffers[1].flags == PRPC_OUT && buffers[1].size >= 32) {
        rc = blake2s(buffers[1].data, 32, buffers[0].data, buffers[0].size, NULL, 0);
        buffers[1].size = rc ? 0 : 32;
    } else return PRPC_INVALID;
    result[0] = (uint64_t)(int64_t)rc;
    return 0;
}
const prpc_plugin prpc_plugin_v1 = {PRPC_ABI, init, invoke, NULL};
