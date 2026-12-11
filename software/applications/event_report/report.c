#include "report.h"
#include <string.h>
#include "event_fixtures.h"

int event_report_framed(const prpc_client *client, unsigned batch, unsigned day,
                        unsigned peak[24], enum event_framing framing)
{
    if (batch != 1 && batch != 2) return PRPC_INVALID;
    if (day >= sizeof(expected_peak) / sizeof(expected_peak[0])) return PRPC_INVALID;
    memset(peak, 0, 24 * sizeof(*peak));
    for (unsigned i = day * 64; i < (day + 1) * 64; i += batch) {
        char input[1536];
        size_t used = 0;
        uint64_t lengths[4] = {0};
        event_value values[2];
        for (unsigned j = 0; j < batch; j++) {
            size_t len = strlen(records[i+j]);
            if (len > sizeof(input) - used) return PRPC_INVALID;
            memcpy(input + used, records[i+j], len);
            lengths[j] = len;
            used += len;
        }
        prpc_buffer buffers[] = {prpc_input(input, used), prpc_output(values, batch * sizeof(*values))};
        prpc_result result;
        if (prpc_invoke(client, framing, framing == EVENT_LENGTHS ? lengths : NULL, buffers, 2, &result) || result.service_status ||
            result.words[0] != batch || result.sizes[1] != batch * sizeof(*values))
            return PRPC_PROTOCOL;
        for (unsigned j = 0; j < batch; j++) {
            event_value v = values[j], expected = expected_events[i+j];
            if (v.time_ms != expected.time_ms || v.significance != expected.significance)
                return PRPC_PROTOCOL;
            uint64_t hour = (v.time_ms - (UINT64_C(1704067200000) + day * UINT64_C(86400000))) / UINT64_C(3600000);
            if (hour >= 24) return PRPC_PROTOCOL;
            if (v.significance > peak[hour]) peak[hour] = (unsigned)v.significance;
        }
    }
    return memcmp(peak, expected_peak[day], sizeof(expected_peak[day])) ? PRPC_PROTOCOL : PRPC_OK;
}

int event_report_day(const prpc_client *client, unsigned batch, unsigned day, unsigned peak[24])
{
    return event_report_framed(client, batch, day, peak, EVENT_NEWLINES);
}

int event_report(const prpc_client *client, unsigned batch, unsigned peak[24])
{
    return event_report_day(client, batch, 0, peak);
}
