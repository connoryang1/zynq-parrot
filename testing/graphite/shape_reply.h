#ifndef PRPC_GRAPHITE_SHAPE_REPLY_H
#define PRPC_GRAPHITE_SHAPE_REPLY_H
#include "prpc.h"
#include "shape.h"
#include <stdbool.h>

typedef struct { uint64_t unverified; } graphite_untrusted_count;

typedef struct {
    int transport_status, service_status;
    graphite_untrusted_count count;
    size_t output_bytes;
} graphite_shape_reply;

static inline graphite_shape_reply graphite_call_shape(const prpc_client *client,
                                                        const prpc_buffer buffers[2])
{
    prpc_result result = {0};
    int status = prpc_invoke(client, 1, NULL, buffers, 2, &result);
    return (graphite_shape_reply){status, result.service_status, {result.words[0]}, result.sizes[1]};
}

static inline bool graphite_verify_count(graphite_shape_reply reply, size_t capacity_bytes,
                                         size_t *count)
{
    *count = 0;
    if (reply.transport_status || reply.service_status || !reply.count.unverified ||
        reply.output_bytes > capacity_bytes || reply.output_bytes % sizeof(glyph) ||
        reply.count.unverified != reply.output_bytes / sizeof(glyph))
        return false;
    *count = reply.output_bytes / sizeof(glyph);
    return true;
}
#endif
