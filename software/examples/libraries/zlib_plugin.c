/* Normal zlib allocator callbacks stay inside the library's protection domain. */
#include "prpc.h"
#include "../../vendor/zlib/zlib.h"
#include <limits.h>
static voidpf allocate(voidpf opaque, uInt count, uInt size)
{
    if (size && (size_t)count > SIZE_MAX / size) return NULL;
    return prpc_alloc(&((prpc_context *)opaque)->persistent, (size_t)count * size);
}
static void release(voidpf opaque, voidpf pointer)
{
    /* Instance lifetime: inflateReset reuses storage, close releases the arena. */
    (void)opaque; (void)pointer;
}
static int init(prpc_context *ctx, const void *config, size_t size)
{
    (void)config;
    if (size) return PRPC_INVALID;
    z_stream *stream = prpc_alloc(&ctx->persistent, sizeof(*stream));
    if (!stream) return PRPC_NOMEM;
    stream->zalloc = allocate; stream->zfree = release; stream->opaque = ctx;
    ctx->state = stream;
    return inflateInit(stream);
}
static int invoke(prpc_context *ctx, uint32_t method, const uint64_t words[4],
                  prpc_buffer *buffers, size_t count, uint64_t result[4])
{
    (void)words;
    z_stream *stream = ctx->state;
    const unsigned input = method == 2;
    const unsigned output = 1 - input;
    int rc;
    if (method == 0 && !count) rc = inflateReset(stream);
    else if ((method == 1 || method == 2) && count == 2 && buffers[input].flags == PRPC_IN &&
             buffers[output].flags == PRPC_OUT && buffers[input].size <= UINT_MAX &&
             buffers[output].size <= UINT_MAX) {
        stream->next_in = buffers[input].data; stream->avail_in = (uInt)buffers[input].size;
        stream->next_out = buffers[output].data; stream->avail_out = (uInt)buffers[output].size;
        rc = inflate(stream, Z_NO_FLUSH);
        result[1] = buffers[input].size - stream->avail_in;
        result[2] = buffers[output].size - stream->avail_out;
        buffers[output].size = (size_t)result[2];
        /* Packet views expire on return; do not retain their pointers. */
        stream->next_in = NULL; stream->next_out = NULL;
        stream->avail_in = stream->avail_out = 0;
    } else return PRPC_INVALID;
    result[0] = (uint64_t)(int64_t)rc;
    result[3] = ctx->persistent.used;
    return 0;
}
static void fini(prpc_context *ctx) { (void)inflateEnd(ctx->state); }
const prpc_plugin prpc_plugin_v1 = {PRPC_ABI, init, invoke, fini};
