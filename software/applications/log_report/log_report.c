#include "log_report.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static int decimal(const char **cursor, uint64_t *value)
{
    const char *p = *cursor;
    if (*p < '0' || *p > '9') return 0;
    uint64_t n = 0;
    do {
        unsigned digit = (unsigned)(*p++ - '0');
        if (n > (UINT64_MAX - digit) / 10) return 0;
        n = n * 10 + digit;
    } while (*p >= '0' && *p <= '9');
    *cursor = p; *value = n; return 1;
}
static void record(log_workspace *w)
{
    w->records++;
    w->line[w->line_used] = 0;
    const char *p = strrchr(w->line, '"');
    uint64_t status = 0, bytes = 0;
    if (!p || w->skipping) { w->malformed++; return; }
    p++;
    while (*p == ' ') p++;
    if (!decimal(&p, &status) || status < 100 || status > 599 || *p != ' ') {
        w->malformed++; return;
    }
    while (*p == ' ') p++;
    int unknown = *p == '-';
    if (unknown) p++;
    else if (!decimal(&p, &bytes)) { w->malformed++; return; }
    while (*p == ' ' || *p == '\r') p++;
    if (*p) { w->malformed++; return; }
    w->classes[status / 100]++;
    w->response_bytes += bytes;
    w->unknown_bytes += (uint64_t)unknown;
}
static void feed(log_workspace *w, const unsigned char *data, size_t size)
{
    w->raw_bytes += size;
    for (size_t i = 0; i < size; i++) {
        if (data[i] == '\n') {
            record(w); w->line_used = 0; w->skipping = 0;
        } else if (!w->skipping) {
            if (w->line_used + 1 == sizeof(w->line)) w->skipping = 1;
            else w->line[w->line_used++] = (char)data[i];
        }
    }
}
int log_report_run(const prpc_client *client, const log_fixture *fixture,
                   size_t input_chunk, size_t output_chunk, log_workspace *w,
                   char *report, size_t report_size)
{
    if (!client || !fixture || !w || !report || !input_chunk || !output_chunk ||
        output_chunk > sizeof(w->output)) return PRPC_INVALID;
    memset(w, 0, sizeof(*w));
    prpc_result result;
    int rc = prpc_invoke(client, 0, NULL, NULL, 0, &result);
    w->calls++;
    if (rc || result.service_status || (int64_t)result.words[0]) return PRPC_PROTOCOL;
    size_t position = 0;
    for (;;) {
        size_t input = fixture->compressed_size - position;
        if (input > input_chunk) input = input_chunk;
        prpc_buffer buffers[] = {prpc_input(fixture->compressed + position, input),
                                  prpc_output(w->output, output_chunk)};
        rc = prpc_invoke(client, 1, NULL, buffers, 2, &result);
        w->calls++;
        if (rc || result.service_status || result.words[1] > input ||
            result.sizes[1] > output_chunk) return PRPC_PROTOCOL;
        position += (size_t)result.words[1];
        feed(w, w->output, result.sizes[1]);
        int64_t code = (int64_t)result.words[0];
        if (code == 1) break; /* Z_STREAM_END, including zlib's checksum check */
        if (code != 0 || (!result.words[1] && !result.sizes[1])) return PRPC_PROTOCOL;
    }
    if (position != fixture->compressed_size || w->raw_bytes != fixture->original_size)
        return PRPC_PROTOCOL;
    w->persistent_used = result.words[3];
    if (w->line_used || w->skipping) record(w);
    int n = snprintf(report, report_size,
        "{\"records\":%" PRIu64 ",\"malformed\":%" PRIu64 ",\"raw_bytes\":%" PRIu64
        ",\"response_bytes\":%" PRIu64 ",\"unknown_bytes\":%" PRIu64
        ",\"status_1xx\":%" PRIu64 ",\"status_2xx\":%" PRIu64 ",\"status_3xx\":%" PRIu64
        ",\"status_4xx\":%" PRIu64 ",\"status_5xx\":%" PRIu64 "}",
        w->records, w->malformed, w->raw_bytes, w->response_bytes, w->unknown_bytes,
        w->classes[1], w->classes[2], w->classes[3], w->classes[4], w->classes[5]);
    return n < 0 || (size_t)n >= report_size ? PRPC_NOMEM : PRPC_OK;
}
