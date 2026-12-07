/* Hardware call budget: a stuck server is unwound like a synchronous
 * fault (cause 10) and the caller resumes exactly once. */
#define RPC_FAULT_RECOVERY_TEST 1
#define RPC_FAULT_CASE 4
#include "mt_protected_rpc_hardware_test.c"
