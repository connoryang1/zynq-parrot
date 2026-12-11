#define JSMN_STATIC
#include "jsmn.h"

/* Read one bounded request and return its token count and final digit. */
__attribute__((section(".text.entry")))
int parse_record(const char *input)
{
    jsmn_parser parser;
    jsmntok_t tokens[8];
    jsmn_init(&parser);
    int n = jsmn_parse(&parser, input, 16, tokens, 8);
    if (n <= 0 || tokens[n - 1].type != JSMN_PRIMITIVE ||
        tokens[n - 1].end != tokens[n - 1].start + 1)
        return -1;
    int digit = input[tokens[n - 1].start] - '0';
    return digit >= 0 && digit <= 9 ? 10 * n + digit : -1;
}
