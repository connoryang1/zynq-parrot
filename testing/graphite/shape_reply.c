#include "shape_reply.h"
#include "target.h"
#include <math.h>
#include <string.h>

unsigned graphite_font_glyphs(const font_file *font)
{
    uint32_t offset, length;
    if (!font_table(font, UINT32_C(0x6d617870), &offset, &length) || length < 6)
        return 0;
    const unsigned char *maxp = font->bytes + offset;
    return (unsigned)maxp[4] * 256u + maxp[5];
}

int graphite_table_callback(void *cookie, uint32_t op, const uint64_t in[4], uint64_t out[4])
{
    graphite_font_source *source = cookie;
    memset(out, 0, 4 * sizeof(*out));
    if (op != TABLE_METHOD || in[0] > UINT32_MAX) return PRPC_UNSUPPORTED;
    uint32_t offset, length;
    if (!source || !source->window || !source->capacity ||
        !font_table(&source->font, (uint32_t)in[0], &offset, &length) || in[1] >= length)
        return PRPC_INVALID;
    size_t pos = (size_t)in[1];
    size_t chunk = length - pos;
    if (chunk > source->capacity) chunk = source->capacity;
    memcpy(source->window, source->font.bytes + offset + pos, chunk);
    out[0] = length;
    out[1] = chunk;
    ++source->requests;
    if (!pos) ++source->table_starts;
    return PRPC_OK;
}

graphite_shape_reply graphite_call_shape(const prpc_client *client, const uint16_t *text,
                                         size_t text_bytes, glyph *output, size_t capacity,
                                         unsigned font_glyphs)
{
    if (!font_glyphs || !output || !capacity || capacity > SIZE_MAX / sizeof(glyph))
        return (graphite_shape_reply){PRPC_INVALID, 0};
    prpc_buffer buf[] = {prpc_input(text, text_bytes), prpc_output(output, capacity * sizeof(glyph))};
    prpc_result result = {0};
    int status = prpc_invoke(client, 1, NULL, buf, 2, &result);
    if (status) return (graphite_shape_reply){status, 0};
    if (result.service_status) return (graphite_shape_reply){PRPC_INVALID, 0};
    uint64_t n = result.words[0];
    if (!n || n > capacity || result.sizes[1] != n * sizeof(glyph))
        return (graphite_shape_reply){PRPC_PROTOCOL, 0};
    for (size_t i = 0; i < n; ++i) {
        if (output[i].id >= font_glyphs || !isfinite(output[i].x) || !isfinite(output[i].y))
            return (graphite_shape_reply){PRPC_PROTOCOL, 0};
    }
    return (graphite_shape_reply){PRPC_OK, (size_t)n};
}
