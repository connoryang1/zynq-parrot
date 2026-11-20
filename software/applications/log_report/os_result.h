#ifndef PRPC_LOG_OS_RESULT_H
#define PRPC_LOG_OS_RESULT_H
#include <stdint.h>
#define PRPC_APP_RESULT_MAGIC UINT64_C(0x5052504341505032)
/* Test-carrier result page only; not a runtime or hardware ABI. The root
 * records the complete caller process lifetime and prints after timing. */
typedef struct {
    uint64_t magic, fixture, mode;
    uint64_t setup, init, run, fini, cleanup, body;
    uint64_t calls, software_calls, hardware_calls;
    char report[512];
} prpc_app_os_result;
#endif
