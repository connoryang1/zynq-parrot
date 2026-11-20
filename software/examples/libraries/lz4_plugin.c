/* Safe block decode: capacities and returned prefixes remain explicit. */
#include "prpc.h"
#include "../../vendor/lz4/lz4.h"
#include <limits.h>
static int invoke(prpc_context *ctx, uint32_t method, const uint64_t words[4],
                  prpc_buffer *buffers, size_t count, uint64_t result[4])
{
    (void)ctx; (void)words;
    if (method != 1 || count != 2 || buffers[0].flags != PRPC_IN ||
        buffers[1].flags != PRPC_OUT || buffers[0].size > INT_MAX ||
        buffers[1].size > INT_MAX) return PRPC_INVALID;
    int n = LZ4_decompress_safe(buffers[0].data, buffers[1].data,
        (int)buffers[0].size, (int)buffers[1].size);
    buffers[1].size = n < 0 ? 0 : (size_t)n;
    result[0] = (uint64_t)(int64_t)n;
    return 0;
}
const prpc_plugin prpc_plugin_v1 = {PRPC_ABI, NULL, invoke, NULL};
