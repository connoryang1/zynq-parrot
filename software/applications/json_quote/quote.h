#ifndef PRPC_JSON_QUOTE_H
#define PRPC_JSON_QUOTE_H
#include "prpc.h"

#define QUOTE_RECORDS 64u
#ifndef QUOTE_STREAMS
#define QUOTE_STREAMS 1u
#endif
#if QUOTE_STREAMS != 1 && QUOTE_STREAMS != 2 && QUOTE_STREAMS != 32
#error Unsupported worker lifetime
#endif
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
    uint64_t call_intervals[QUOTE_RECORDS * QUOTE_STREAMS];
} quote_stats;

/* batch=1 releases each input only after checking and formatting the prior
 * reply. Offline batches of 16 or 64 replay the identical known-ahead stream
 * when they fit the compiled QUOTE_BATCH capacity. */
int quote_run(const prpc_client *, unsigned batch, quote_clock, quote_stats *);
int quote_run_streams(const prpc_client *, unsigned batch, unsigned streams,
                      quote_clock, quote_stats *);
#endif
