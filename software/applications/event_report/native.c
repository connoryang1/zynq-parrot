#define _GNU_SOURCE
#ifdef NDEBUG
#error This measurement requires result checks.
#endif
#include "report.h"
#include "prpc_process.h"
#include "library_workloads.h"
#include <assert.h>
#include <dlfcn.h>
#include <inttypes.h>
#include <stdalign.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static uint64_t now(void)
{
    struct timespec t;
    assert(!clock_gettime(CLOCK_MONOTONIC_RAW, &t));
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

int main(int argc, char **argv)
{
    if (argc != 5 && argc != 6) return 2;
    if (argc == 6 && strcmp(argv[5], "lengths")) return 2;
    if (strcmp(argv[4], "1") && strcmp(argv[4], "2")) return 2;
    unsigned batch = (unsigned)(argv[4][0] - '0');
    prpc_client client;
    prpc_process *process = NULL;
    prpc_direct direct;
    void *object = NULL;
    alignas(max_align_t) unsigned char persistent[1024], scratch[1024];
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
    unsigned peak[24];
    assert(!event_report_framed(&client, batch, 0, peak, argc == 6 ? EVENT_LENGTHS : EVENT_NEWLINES));
    uint64_t processed = now();
    if (process) assert(!prpc_process_close(process));
    else {
        prpc_direct_close(&direct);
        assert(!dlclose(object));
    }
    uint64_t finished = now();
    printf("%s,%u,%u,%" PRIu64 ",%" PRIu64 "\n", argv[3], batch, 64 / batch,
           processed - opened, finished - begin);
}
