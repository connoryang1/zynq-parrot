/* Bounded configuration/message parsing with the unmodified jsmn parser. */
#include "prpc.h"
#define JSMN_STRICT
#include "../../vendor/jsmn/jsmn.h"
#include <string.h>
typedef struct { jsmntok_t *tokens; unsigned capacity; uint64_t calls; } parser_state;
static int init(prpc_context *ctx, const void *config, size_t size)
{
    uint64_t capacity = 1024;
    if (size) { if (size != sizeof(capacity)) return PRPC_INVALID; memcpy(&capacity, config, size); }
    if (!capacity || capacity > 1024) return PRPC_INVALID;
    parser_state *state = prpc_alloc(&ctx->persistent, sizeof(*state));
    if (!state) return PRPC_NOMEM;
    state->tokens = prpc_alloc(&ctx->persistent, (size_t)capacity * sizeof(*state->tokens));
    if (!state->tokens) return PRPC_NOMEM;
    state->capacity = (unsigned)capacity;
    ctx->state = state;
    return 0;
}
static int invoke(prpc_context *ctx, uint32_t method, const uint64_t words[4],
                  prpc_buffer *buffers, size_t count, uint64_t result[4])
{
    (void)words;
    if (method != 1 || count != 1 || buffers[0].flags != PRPC_IN) return PRPC_INVALID;
    parser_state *state = ctx->state;
    jsmn_parser parser;
    jsmn_init(&parser);
    int n = jsmn_parse(&parser, buffers[0].data, buffers[0].size, state->tokens, state->capacity);
    result[0] = (uint64_t)(int64_t)n;
    result[1] = n > 0 ? (uint64_t)state->tokens[0].type : 0;
    result[2] = n > 0 ? (uint64_t)state->tokens[0].end : 0;
    result[3] = ++state->calls;
    return 0;
}
const prpc_plugin prpc_plugin_v1 = {PRPC_ABI, init, invoke, NULL};
