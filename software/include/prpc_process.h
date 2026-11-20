#ifndef PRPC_PROCESS_H
#define PRPC_PROCESS_H
#include "prpc.h"
typedef struct prpc_process prpc_process;
typedef struct {
    const char *worker_path, *plugin_path;
    const void *config;
    size_t config_size;
    unsigned timeout_ms; /* absolute deadline for each complete exchange */
    prpc_callback_fn callback;
    void *callback_cookie;
} prpc_process_config;
/* init_status reports a plugin initialization error separately from transport. */
int prpc_process_open(prpc_process **, const prpc_process_config *, int *init_status);
prpc_client prpc_process_client(prpc_process *);
int prpc_process_call(prpc_process *, const prpc_call *, prpc_result *);
/* close releases even a poisoned worker; fini is attempted only when healthy. */
int prpc_process_close(prpc_process *);
#endif
