#ifndef PRPC_EVENT_REPORT_H
#define PRPC_EVENT_REPORT_H
#include "prpc.h"
typedef struct { uint64_t time_ms, significance; } event_value;
int event_report_day(const prpc_client *client, unsigned batch, unsigned day, unsigned peak[24]);
int event_report(const prpc_client *client, unsigned batch, unsigned peak[24]);
#endif
