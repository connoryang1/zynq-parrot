#define JSMN_STRICT
#define JSMN_STATIC
#include "jsmn.h"

static int named(const char *s, jsmntok_t token, const char *name)
{
    if (token.type != JSMN_STRING)
        return 0;
    for (int i = token.start; i < token.end; ++i)
        if (!*name || s[i] != *name++)
            return 0;
    return *name == 0;
}

/* Return the numeric significance under the feature's properties object. */
__attribute__((section(".text.entry")))
int parse_record(const char *input, unsigned length)
{
    jsmn_parser parser;
    jsmntok_t tokens[96];
    jsmn_init(&parser);
    if (length > 1016)
        return -1;
    int n = jsmn_parse(&parser, input, length, tokens, 96);
    if (n < 3 || tokens[0].type != JSMN_OBJECT || tokens[0].end != (int)length)
        return -1;
    int properties_end = 0;
    for (int i = 1; i + 1 < n; ++i) {
        if (named(input, tokens[i], "properties") && tokens[i+1].type == JSMN_OBJECT)
            properties_end = tokens[i+1].end;
        if (tokens[i].start >= properties_end || !named(input, tokens[i], "sig"))
            continue;
        jsmntok_t v = tokens[i+1];
        if (v.type != JSMN_PRIMITIVE || v.end <= v.start || v.end - v.start > 6)
            return -1;
        int value = 0;
        for (int j = v.start; j < v.end; ++j) {
            int digit = input[j] - '0';
            if (digit < 0 || digit > 9)
                return -1;
            value = 10 * value + digit;
        }
        return value;
    }
    return -1;
}
