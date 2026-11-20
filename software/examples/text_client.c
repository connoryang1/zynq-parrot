/* Replace a local library call with a wrapper; keep the rest of the app local. */
#include "prpc_process.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: %s WORKER PLUGIN TEXT\n", argv[0]);
        return 2;
    }
    size_t size = strlen(argv[3]) + 1;
    if (size > PRPC_DATA_SIZE / 2) return 2;
    char *output = malloc(size);
    if (!output) return 2;
    uint64_t seed = 9;
    prpc_process_config config = {.worker_path = argv[1], .plugin_path = argv[2],
        .config = &seed, .config_size = sizeof(seed), .timeout_ms = 1000};
    prpc_process *library;
    int init_status;
    int rc = prpc_process_open(&library, &config, &init_status);
    if (rc) { free(output); return 1; }
    prpc_client client = prpc_process_client(library);
    prpc_buffer buffers[] = {prpc_input(argv[3], size), prpc_output(output, size)};
    prpc_result result;
    rc = prpc_invoke(&client, 1, NULL, buffers, 2, &result);
    if (!rc && !result.service_status) printf("%s\n", output);
    else rc = 1;
    if (prpc_process_close(library)) rc = 1;
    free(output);
    return rc;
}
