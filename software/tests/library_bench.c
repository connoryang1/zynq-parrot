#define _GNU_SOURCE
#include "prpc_process.h"
#include "library_workloads.h"
#include <assert.h>
#include <dlfcn.h>
#include <sched.h>
#include <stdalign.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static uint64_t now(void)
{
    struct timespec t;
    assert(!clock_gettime(CLOCK_MONOTONIC_RAW, &t));
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}
static int order(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}
static void run(const prpc_fixture *f, const prpc_plugin *plugin, const char *worker,
                const char *path, unsigned mode, unsigned samples, unsigned trial)
{
    alignas(max_align_t) unsigned char persistent[65536], scratch[65536];
    unsigned char output[4096];
    prpc_direct direct;
    prpc_process *process = NULL;
    prpc_client client;
    uint64_t begin = now();
    if (mode == 2) {
        prpc_process_config config = {.worker_path = worker, .plugin_path = path, .timeout_ms = 5000};
        int init_status;
        assert(prpc_process_open(&process, &config, &init_status) == 0);
        client = prpc_process_client(process);
    } else {
        assert(!prpc_direct_initialize(&direct, plugin, mode == 0,
            persistent, sizeof(persistent), scratch, sizeof(scratch)));
        client = prpc_direct_client(&direct);
    }
    uint64_t init = now() - begin;
    uint64_t *times = calloc(samples, sizeof(*times));
    assert(times);
    uint64_t first = 0;
    prpc_result r;
    for (unsigned i = 0; i <= samples; i++) {
        memset(output, 0xa5, sizeof(output));
        begin = now();
        int rc = prpc_library_operation(&client, f, output, &r);
        uint64_t elapsed = now() - begin;
        if (rc || !prpc_library_verify(f, output, &r)) {
            fprintf(stderr, "FAIL library=%s mode=%u rc=%d status=%d code=%lld lengths=%zu/%zu memory=%llu\n",
                f->name, mode, rc, r.service_status, (long long)r.words[0], r.sizes[0],
                r.sizes[1], (unsigned long long)r.words[3]);
            abort();
        }
        if (i) times[i-1] = elapsed;
        else first = elapsed;
    }
    /* Grow the batch until the timing bracket dwarfs the host clock cost.
     * No clock call occurs inside an operation; record the actual divisor. */
    unsigned batch_operations = samples;
    uint64_t batch;
    do {
        memset(output, 0xa5, sizeof(output));
        begin = now();
        for (unsigned i = 0; i < batch_operations; i++)
            assert(!prpc_library_operation(&client, f, output, &r));
        batch = now() - begin;
        assert(prpc_library_verify(f, output, &r));
        if (samples < 16 || batch >= 20000000 || batch_operations >= (1u << 20)) break;
        batch_operations *= 2;
    } while (1);
    qsort(times, samples, sizeof(*times), order);
    const char *modes[] = {"function", "runtime-direct", "process"};
    printf("PRPC_LIBRARY case=%s path=%s trial=%u input=%zu output=%zu calls=%u samples=%u init_ns=%llu first_ns=%llu min_ns=%llu median_ns=%llu p95_ns=%llu max_ns=%llu batch_ns=%llu batch_operations=%u batch_ns_per_operation=%llu arena_bytes=%llu\n",
        f->name, modes[mode], trial, f->input_size, f->output_size, prpc_library_call_count(f), samples,
        (unsigned long long)init, (unsigned long long)first, (unsigned long long)times[0],
        (unsigned long long)times[samples/2], (unsigned long long)times[(samples*95+99)/100-1],
        (unsigned long long)times[samples-1], (unsigned long long)batch,
        batch_operations, (unsigned long long)(batch/batch_operations),
        (unsigned long long)(f->library == LIB_ZLIB ? r.words[3] : 0));
    free(times);
    if (process) assert(!prpc_process_close(process));
    else prpc_direct_close(&direct);
}
int main(int argc, char **argv)
{
    assert(argc >= 3 && argc <= 5);
    unsigned samples = argc > 3 ? (unsigned)strtoul(argv[3], NULL, 10) : 128;
    unsigned trial = argc > 4 ? (unsigned)strtoul(argv[4], NULL, 10) : 0;
    assert(samples >= 2 && samples <= 4096);
    cpu_set_t mask;
    assert(!sched_getaffinity(0, sizeof(mask), &mask));
    int cpu;
    for (cpu = 0; cpu < CPU_SETSIZE && !CPU_ISSET(cpu, &mask); cpu++) {}
    assert(cpu < CPU_SETSIZE);
    CPU_ZERO(&mask); CPU_SET(cpu, &mask);
    assert(!sched_setaffinity(0, sizeof(mask), &mask));
    uint64_t control[128];
    for (unsigned i = 0; i < 128; i++) { uint64_t begin = now(); control[i] = now()-begin; }
    qsort(control, 128, sizeof(*control), order);
    printf("PRPC_LIBRARY_TIMEBASE counter=CLOCK_MONOTONIC_RAW cpu=%d placement=same-cpu timer_median_ns=%llu correction=none samples=%u trial=%u\n",
        cpu, (unsigned long long)control[64], samples, trial);
    const char *names[] = {"json", "lz4", "blake2", "zlib"};
    for (unsigned library = 0; library < 4; library++) {
        char path[4096];
        assert(snprintf(path, sizeof(path), "%s/%s-plugin.so", argv[2], names[library]) < (int)sizeof(path));
        void *object = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (!object) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 1; }
        const prpc_plugin *plugin = dlsym(object, "prpc_plugin_v1");
        assert(plugin && plugin->abi == PRPC_ABI);
        for (size_t i = 0; i < prpc_library_fixture_count; i++)
            if (prpc_library_fixtures[i].library == library)
                for (unsigned j = 0; j < 3; j++)
                    run(&prpc_library_fixtures[i], plugin, argv[1], path, (j+trial)%3, samples, trial);
        dlclose(object);
    }
    puts("PASS real libraries: JSON, LZ4, incremental BLAKE2s, zlib allocator/stream transactions");
}
