/* Safe block decode: capacities and returned prefixes remain explicit. */
#include "prpc.h"
#include "../../vendor/lz4/lz4.h"
#include <limits.h>
static int invoke(prpc_context *ctx, uint32_t method, const uint64_t words[4],
                  prpc_buffer *buffers, size_t count, uint64_t result[4])
{
    (void)ctx; (void)words;
    const unsigned in = method == 2;
    const unsigned out = 1 - in;
    if ((method != 1 && method != 2) || count != 2 || buffers[in].flags != PRPC_IN ||
        buffers[out].flags != PRPC_OUT || buffers[in].size > INT_MAX ||
        buffers[out].size > INT_MAX) return PRPC_INVALID;
    int n = LZ4_decompress_safe(buffers[in].data, buffers[out].data,
        (int)buffers[in].size, (int)buffers[out].size);
    buffers[out].size = n < 0 ? 0 : (size_t)n;
    result[0] = (uint64_t)(int64_t)n;
    return 0;
}
const prpc_plugin prpc_plugin_v1 = {PRPC_ABI, NULL, invoke, NULL};
