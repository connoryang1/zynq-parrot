/* Parse newline-framed [SKU,quantity] requests with the vendored jsmn. */
#include "quote.h"
#define JSMN_STRICT
#include "../../vendor/jsmn/jsmn.h"
#include <string.h>

static int unsigned_field(const char *data, const jsmntok_t *token, uint32_t *value)
{
    if (token->type != JSMN_PRIMITIVE || token->end <= token->start ||
        token->end - token->start > 3) return PRPC_INVALID;
    uint32_t n = 0;
    for (int i = token->start; i < token->end; ++i) {
        if (data[i] < '0' || data[i] > '9') return PRPC_INVALID;
        n = 10 * n + (uint32_t)(data[i] - '0');
    }
    *value = n;
    return PRPC_OK;
}

static int parse(void *output, const char *data, size_t size)
{
    jsmn_parser parser;
    jsmntok_t tokens[3];
    jsmn_init(&parser);
    int count = jsmn_parse(&parser, data, size, tokens, 3);
    if (count != 3 || tokens[0].type != JSMN_ARRAY || tokens[0].size != 2 ||
        tokens[0].start != 0 || tokens[0].end != (int)size) return PRPC_INVALID;
    quote_item item;
    if (unsigned_field(data, &tokens[1], &item.sku) ||
        unsigned_field(data, &tokens[2], &item.quantity)) return PRPC_INVALID;
    memcpy(output, &item, sizeof(item));
    return PRPC_OK;
}

static int invoke(prpc_context *ctx, uint32_t method, const uint64_t words[4],
                  prpc_buffer *buf, size_t count, uint64_t result[4])
{
    (void)ctx;
    (void)words;
    if (method != 1 || count != 2 || buf[0].flags != PRPC_IN ||
        buf[1].flags != PRPC_OUT || !buf[0].size || buf[0].size > QUOTE_BATCH * QUOTE_TEXT_MAX)
        return PRPC_INVALID;
    const char *data = buf[0].data;
    size_t start = 0, n = 0;
    for (size_t i = 0; i < buf[0].size; ++i) {
        if (data[i] != '\n') continue;
        if (n >= QUOTE_BATCH || n >= buf[1].size / sizeof(quote_item)) return PRPC_INVALID;
        if (parse((char *)buf[1].data + n * sizeof(quote_item), data + start, i - start))
            return PRPC_INVALID;
        start = i + 1;
        ++n;
    }
    if (start != buf[0].size || !n) return PRPC_INVALID;
    buf[1].size = n * sizeof(quote_item);
    result[0] = n;
    return PRPC_OK;
}
const prpc_plugin prpc_plugin_v1 = { PRPC_ABI, NULL, invoke, NULL };
