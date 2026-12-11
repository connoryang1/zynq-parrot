#define _GNU_SOURCE
#ifdef NDEBUG
#error The benchmark requires assertions to verify every sample.
#endif
#include "quote.h"
#include "library_workloads.h"
#include "prpc_process.h"
#include <assert.h>
#include <dlfcn.h>
#include <inttypes.h>
#include <stdalign.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint64_t now(void)
{
    struct timespec t;
    assert(clock_gettime(CLOCK_MONOTONIC_RAW, &t) == 0);
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

int main(int argc, char **argv)
{
    if (argc != 5) return 2;
    char batch_arg[8];
    snprintf(batch_arg, sizeof(batch_arg), "%u", (unsigned)QUOTE_BATCH);
    unsigned batch;
    if (!strcmp(argv[4], "1")) batch = 1;
    else if (!strcmp(argv[4], "16")) batch = 16;
    else if (!strcmp(argv[4], batch_arg)) batch = QUOTE_BATCH;
    else return 2;
    prpc_client client;
    prpc_direct direct;
    prpc_process *process = NULL;
    alignas(max_align_t) unsigned char persistent[1024], scratch[1024];
    void *object = NULL;
    uint64_t begin = now();
    if (!strcmp(argv[3], "direct")) {
        object = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
        assert(object);
        const prpc_plugin *plugin = dlsym(object, "prpc_plugin_v1");
        assert(plugin && !prpc_direct_initialize(&direct, plugin, 1, persistent,
                    sizeof(persistent), scratch, sizeof(scratch)));
        client = prpc_direct_client(&direct);
    } else if (!strcmp(argv[3], "process")) {
        prpc_process_config config = {.worker_path=argv[1], .plugin_path=argv[2], .timeout_ms=5000};
        int status;
        assert(!prpc_process_open(&process, &config, &status) && !status);
        client = prpc_process_client(process);
    } else return 2;
    uint64_t opened = now();
    quote_stats stats;
    assert(!quote_run_streams(&client, batch, QUOTE_STREAMS, now, &stats));
    uint64_t processed = now();
    if (process) assert(!prpc_process_close(process));
    else {
        prpc_direct_close(&direct);
        assert(!dlclose(object));
    }
    uint64_t finished = now();
    printf("%s,%u,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
           ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",
           argv[3], batch, stats.requests, stats.calls, stats.input_bytes, stats.output_bytes,
           stats.digest, opened - begin, stats.elapsed, finished - processed, finished - begin);
    for (unsigned i = 0; i < stats.calls; ++i) printf("%s%" PRIu64, i ? "," : "", stats.call_intervals[i]);
    puts("");
}
