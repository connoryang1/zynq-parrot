#ifndef PRPC_LOG_REPORT_H
#define PRPC_LOG_REPORT_H
#include "prpc.h"
#include <stddef.h>
#include <stdint.h>
#define LOG_REPORT_OUTPUT_MAX 32768u
#define LOG_REPORT_LINE_MAX 8192u
#define LOG_REPORT_REPEATS 8u
#define LOG_REPORT_TEXT_MAX 192u
typedef struct {
    const char *name;
    const unsigned char *compressed;
    size_t compressed_size, original_size;
    const char *expected;
} log_fixture;
extern const log_fixture log_fixtures[];
extern const size_t log_fixture_count;
typedef struct {
    unsigned char output[LOG_REPORT_OUTPUT_MAX];
    char line[LOG_REPORT_LINE_MAX];
    size_t line_used;
    int skipping;
    uint64_t records, malformed, raw_bytes, response_bytes, unknown_bytes, classes[6];
    uint64_t calls, persistent_used;
} log_workspace;
/* Complete memory-resident report: reset stream, decode all chunks, parse and
 * aggregate every record, then render canonical JSON. Lifecycle is measured
 * separately by the carrier and included in its complete-job total. */
int log_report_run(const prpc_client *, const log_fixture *, size_t input_chunk,
                   size_t output_chunk, log_workspace *, char *report, size_t report_size);
#endif
