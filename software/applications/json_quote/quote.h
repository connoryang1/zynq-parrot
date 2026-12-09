#ifndef PRPC_JSON_QUOTE_H
#define PRPC_JSON_QUOTE_H
#include "prpc.h"

#define QUOTE_RECORDS 64u
#ifndef QUOTE_BATCH
#define QUOTE_BATCH 16u
#endif
#if QUOTE_BATCH != 16 && QUOTE_BATCH != 64
#error Unsupported offline batch size
#endif
#define QUOTE_TEXT_MAX 32u

/* Fixed-width wire result; both sides copy through byte-aligned buffers. */
typedef struct { uint32_t sku, quantity; } quote_item;
typedef uint64_t (*quote_clock)(void);
typedef struct {
    uint64_t calls, requests, input_bytes, output_bytes, digest, elapsed;
    uint64_t call_intervals[QUOTE_RECORDS];
} quote_stats;

/* batch=1 releases each input only after checking and formatting the prior
 * reply. batch=QUOTE_BATCH replays the identical known-ahead request stream. */
int quote_run(const prpc_client *, unsigned batch, quote_clock, quote_stats *);
#endif
