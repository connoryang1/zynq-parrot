#ifndef PRPC_QUOTE_CONTROLS_H
#define PRPC_QUOTE_CONTROLS_H
#include <stdint.h>
/* Reserved messages of this test image, outside the plugin ABI. */
#define QUOTE_SYNC_CONTROL UINT64_C(0x51554f5401)
#define QUOTE_BUDGET_CONTROL UINT64_C(0x51554f5402)
#define QUOTE_CONTROL_COOKIE UINT64_C(0x51554f54)
#endif
