#include "quote.h"
#include <stdio.h>
#include <string.h>

/* The expected quote comes from the fixture, independently of parser output.
 * Every candidate response is range checked before indexing the price table. */
static const struct { const char *request; uint32_t cents; } fixtures[] = {
    {"[0,1]\n", 125}, {"[1,2]\n", 538}, {"[2,3]\n", 927}, {"[3,4]\n", 1684},
    {"[4,5]\n", 2515}, {"[5,6]\n", 3714}, {"[6,7]\n", 4963}, {"[7,8]\n", 6584},
    {"[1,3]\n", 807}, {"[2,5]\n", 1545}, {"[3,7]\n", 2947}, {"[4,9]\n", 4527},
    {"[5,2]\n", 1238}, {"[6,4]\n", 2836}, {"[7,6]\n", 4938}, {"[0,8]\n", 1000}
};
static const uint32_t prices[] = {125, 269, 309, 421, 503, 619, 709, 823};
#define NUM_FIXTURES (sizeof(fixtures) / sizeof(fixtures[0]))
static unsigned next_index(unsigned position, uint32_t reply)
{
    return (position + reply) % NUM_FIXTURES;
}

int quote_run_streams(const prpc_client *client, unsigned batch, unsigned streams,
                      quote_clock clock, quote_stats *stats)
{
    if (batch != 1 && batch != 16 && batch != QUOTE_BATCH) return PRPC_INVALID;
    if (!streams || streams > QUOTE_STREAMS) return PRPC_INVALID;
    unsigned offline[QUOTE_RECORDS];
    if (batch > 1) {
        unsigned index = 0;
        for (unsigned i = 0; i < QUOTE_RECORDS; ++i) {
            offline[i] = index;
            index = next_index(i + 1, fixtures[index].cents);
        }
    }
    memset(stats, 0, sizeof(*stats));
    unsigned live = 0;
    uint64_t begin = clock();
    for (unsigned stream = 0; stream < streams; ++stream) {
        live = 0;
        stats->digest = 0;
        for (unsigned i = 0; i < QUOTE_RECORDS; i += batch) {
            uint64_t start = clock();
            char input[QUOTE_BATCH * QUOTE_TEXT_MAX];
            quote_item items[QUOTE_BATCH];
            size_t used = 0;
            for (unsigned j = 0; j < batch; ++j) {
                unsigned index = batch == 1 ? live : offline[i + j];
                const char *source = fixtures[index].request;
                size_t length = strlen(source);
                if (length > sizeof(input) - used) return PRPC_INVALID;
                memcpy(input + used, source, length);
                used += length;
            }
            prpc_buffer buffers[] = {prpc_input(input, used), prpc_output(items, batch * sizeof(*items))};
            prpc_result result;
            int rc = prpc_invoke(client, 1, NULL, buffers, 2, &result);
            if (rc || result.service_status || result.words[0] != batch ||
                result.sizes[1] != batch * sizeof(*items)) return PRPC_PROTOCOL;
            for (unsigned j = 0; j < batch; ++j) {
                quote_item item = items[j];
                if (item.sku >= sizeof(prices) / sizeof(prices[0]) ||
                    item.quantity < 1 || item.quantity > 9) return PRPC_PROTOCOL;
                uint32_t cents = prices[item.sku] * item.quantity;
                if (cents != fixtures[live].cents) return PRPC_PROTOCOL;
                char reply[QUOTE_TEXT_MAX];
                int length = snprintf(reply, sizeof(reply), "{\"cents\":%u}", (unsigned)cents);
                if (length < 0 || (size_t)length >= sizeof(reply)) return PRPC_PROTOCOL;
                for (int k = 0; k < length; ++k) stats->digest = stats->digest * 31 + (unsigned char)reply[k];
                live = next_index(i + j + 1, cents);
            }
            stats->call_intervals[stats->calls++] = clock() - start;
            stats->requests += batch;
            stats->input_bytes += used;
            stats->output_bytes += result.sizes[1];
        }
        if (stats->digest != UINT64_C(14352273844991147341)) return PRPC_PROTOCOL;
    }
    stats->elapsed = clock() - begin;
    return PRPC_OK;
}

int quote_run(const prpc_client *client, unsigned batch, quote_clock clock, quote_stats *stats)
{
    return quote_run_streams(client, batch, 1, clock, stats);
}
