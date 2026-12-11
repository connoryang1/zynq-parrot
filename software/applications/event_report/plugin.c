#include "report.h"
#define JSMN_STRICT
#define JSMN_STATIC
#include "../../vendor/jsmn/jsmn.h"
#include <string.h>

static const jsmntok_t *field(const char *s, const jsmntok_t *object,
                              const jsmntok_t *end, const char *name)
{
    if (!object || object->type != JSMN_OBJECT) return NULL;
    const jsmntok_t *key = object + 1;
    size_t len = strlen(name);
    while (end - key >= 2 && key->start < object->end) {
        const jsmntok_t *value = key + 1;
        if (key->type != JSMN_STRING || value->end > object->end) return NULL;
        if ((size_t)(key->end - key->start) == len && !memcmp(s + key->start, name, len))
            return value;
        key = value + 1;
        while (key < end && key->start < value->end) key++;
        if (key == end) break;
    }
    return NULL;
}

static int integer(const char *s, const jsmntok_t *t, uint64_t *out)
{
    if (!t || t->type != JSMN_PRIMITIVE || t->end <= t->start) return 0;
    uint64_t v = 0;
    for (int i = t->start; i < t->end; i++) {
        unsigned digit = (unsigned)(s[i] - '0');
        if (digit > 9 || v > (UINT64_MAX - digit) / 10) return 0;
        v = v * 10 + digit;
    }
    *out = v;
    return 1;
}

static int invoke(prpc_context *ctx, uint32_t method, const uint64_t words[4],
                  prpc_buffer *buf, size_t count, uint64_t result[4])
{
    (void)ctx;
    if ((method != EVENT_NEWLINES && method != EVENT_LENGTHS) || count != 2 || buf[0].flags != PRPC_IN ||
        buf[1].flags != PRPC_OUT || !buf[0].size || buf[0].size > 1536) return PRPC_INVALID;
    const char *s = buf[0].data;
    size_t begin = 0, n = 0;
    while (begin < buf[0].size) {
        if (n >= 2 || n >= buf[1].size / sizeof(event_value)) return PRPC_INVALID;
        size_t i = begin;
        if (method == EVENT_LENGTHS) {
            if (!words[n] || words[n] > buf[0].size - begin) return PRPC_INVALID;
            i += (size_t)words[n] - 1;
        } else {
            while (i < buf[0].size && s[i] != '\n') i++;
        }
        if (i == buf[0].size || s[i] != '\n') return PRPC_INVALID;
        jsmn_parser parser;
        jsmntok_t tokens[96];
        jsmn_init(&parser);
        const char *record = s + begin;
        int nt = jsmn_parse(&parser, record, i - begin, tokens, 96);
        if (nt < 1 || tokens[0].start != 0 || tokens[0].end != (int)(i-begin)) return PRPC_INVALID;
        const jsmntok_t *end = tokens + nt;
        const jsmntok_t *props = field(record, tokens, end, "properties");
        event_value v;
        if (!integer(record, field(record, props, end, "time"), &v.time_ms) ||
            !integer(record, field(record, props, end, "sig"), &v.significance)) return PRPC_INVALID;
        memcpy((char *)buf[1].data + n * sizeof(v), &v, sizeof(v));
        n++;
        begin = i + 1;
    }
    if (!n || begin != buf[0].size) return PRPC_INVALID;
    buf[1].size = n * sizeof(event_value);
    result[0] = n;
    return PRPC_OK;
}
const prpc_plugin prpc_plugin_v1 = {PRPC_ABI, NULL, invoke, NULL};
