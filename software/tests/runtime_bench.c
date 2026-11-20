#define _GNU_SOURCE
#include "prpc_process.h"
#include <assert.h>
#include <dlfcn.h>
#include <sched.h>
#include <stdalign.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define SAMPLES 512
static uint64_t now(void)
{
    struct timespec t;
    assert(!clock_gettime(CLOCK_MONOTONIC_RAW, &t));
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}
static int compare(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}
static int callback(void *cookie, uint32_t op, const uint64_t in[4], uint64_t out[4])
{
    (void)cookie;
    if (op == 12) out[0] = in[0] + 10;
    return 0;
}
static void run(const char *path, const prpc_plugin *plugin,
                 const prpc_process_config *config, size_t bytes, unsigned method)
{
    alignas(max_align_t) unsigned char persistent[65536], scratch[65536];
    prpc_server server = {.plugin = plugin, .context = {
        .persistent = {persistent, sizeof(persistent), 0},
        .scratch = {scratch, sizeof(scratch), 0}, .callback = callback}};
    unsigned char input[4096], output[4096];
    memset(input, 'a', sizeof(input));
    prpc_call call = {.method = method, .words = {17}, .count = bytes ? 2 : 0,
        .buffers = {{input, bytes, PRPC_IN}, {output, bytes, PRPC_OUT}}};
    prpc_result result;
    const int mode = !strcmp(path, "process") ? 2 : !strcmp(path, "runtime-direct");
    prpc_process *process = NULL;
    uint64_t init_start = now();
    if (mode == 2) {
        int status;
        assert(prpc_process_open(&process, config, &status) == 0);
    } else {
        prpc_packet p = {.abi = PRPC_WIRE_ABI, .kind = PRPC_INIT,
                          .used = (uint32_t)config->config_size};
        memcpy(p.data, config->config, config->config_size);
        prpc_dispatch(&server, &p);
        assert(!p.status && !p.service_status);
    }
    uint64_t init_ns = now() - init_start;
    uint64_t samples[SAMPLES], first = 0, sum = 0;
    for (unsigned i = 0; i <= SAMPLES; i++) {
        uint64_t begin = now();
        if (mode == 2) {
            assert(prpc_process_call(process, &call, &result) == 0);
        } else if (mode == 1) {
            prpc_packet p;
            assert(prpc_pack(&call, &p) == 0);
            prpc_dispatch(&server, &p);
            assert(prpc_unpack(&call, &p, &result) == 0);
        } else {
            server.context.callbacks = 0;
            server.context.scratch.used = 0;
            result.service_status = plugin->invoke(&server.context, method,
                call.words, call.buffers, call.count, result.words);
            /* Match the runtime's required scratch erasure. */
            memset(scratch, 0, server.context.scratch.used);
            server.context.scratch.used = 0;
        }
        uint64_t elapsed = now() - begin;
        assert(!result.service_status);
        if (method == 1) {
            uint64_t hash = *(const uint64_t *)config->config;
            for (size_t j = 0; j < bytes; j++) {
                hash = hash * 33 + 'A';
                assert(output[j] == 'A');
            }
            assert(result.words[0] == hash && result.words[1] == i + 1);
        } else assert(result.words[0] == (method == 2 ? 27 : 9));
        if (!i) first = elapsed;
        else { samples[i-1] = elapsed; sum += elapsed; }
    }
    /* A second batch brackets the whole loop once, exposing timer overhead
     * instead of subtracting it from per-operation percentile samples. */
    uint64_t batch_start = now();
    for (unsigned i = 0; i < SAMPLES; i++) {
        if (mode == 2) {
            assert(prpc_process_call(process, &call, &result) == 0);
        } else if (mode == 1) {
            prpc_packet p;
            assert(prpc_pack(&call, &p) == 0);
            prpc_dispatch(&server, &p);
            assert(prpc_unpack(&call, &p, &result) == 0);
        } else {
            server.context.callbacks = 0;
            server.context.scratch.used = 0;
            result.service_status = plugin->invoke(&server.context, method,
                call.words, call.buffers, call.count, result.words);
            /* Match the runtime's required scratch erasure. */
            memset(scratch, 0, server.context.scratch.used);
            server.context.scratch.used = 0;
        }
    }
    uint64_t batch_ns = now() - batch_start;
    assert(!result.service_status);
    if (method == 1) assert(result.words[1] == 2 * SAMPLES + 1);
    qsort(samples, SAMPLES, sizeof(*samples), compare);
    printf("PRPC_BENCH path=%s method=%u bytes=%zu samples=%u init_ns=%llu first_ns=%llu min_ns=%llu median_ns=%llu p95_ns=%llu p99_ns=%llu max_ns=%llu total_ns=%llu batch_ns=%llu batch_ns_per_op=%llu batch_ops_per_second=%llu\n",
        path, method, bytes, SAMPLES, (unsigned long long)init_ns,
        (unsigned long long)first, (unsigned long long)samples[0],
        (unsigned long long)samples[SAMPLES/2],
        (unsigned long long)samples[(SAMPLES*95+99)/100-1],
        (unsigned long long)samples[(SAMPLES*99+99)/100-1],
        (unsigned long long)samples[SAMPLES-1], (unsigned long long)sum,
        (unsigned long long)batch_ns, (unsigned long long)(batch_ns/SAMPLES),
        (unsigned long long)(1000000000ull*SAMPLES/batch_ns));
    if (process) assert(prpc_process_close(process) == 0);
    else {
        prpc_packet p = {.abi = PRPC_WIRE_ABI, .kind = PRPC_CLOSE};
        prpc_dispatch(&server, &p);
        assert(!p.status);
    }
}
int main(int argc, char **argv)
{
    assert(argc == 3);
    cpu_set_t allowed;
    assert(!sched_getaffinity(0, sizeof(allowed), &allowed));
    int cpu;
    for (cpu = 0; cpu < CPU_SETSIZE && !CPU_ISSET(cpu, &allowed); cpu++) {}
    assert(cpu < CPU_SETSIZE);
    CPU_ZERO(&allowed); CPU_SET(cpu, &allowed);
    assert(!sched_setaffinity(0, sizeof(allowed), &allowed));
    printf("PRPC_TIMEBASE counter=CLOCK_MONOTONIC_RAW unit=ns cpu=%d placement=caller-worker-same-cpu samples=%u cache=uncontrolled-warm-after-first\n", cpu, SAMPLES);
    uint64_t timer_samples[SAMPLES];
    for (unsigned i = 0; i < SAMPLES; i++) {
        uint64_t begin = now();
        timer_samples[i] = now() - begin;
    }
    qsort(timer_samples, SAMPLES, sizeof(*timer_samples), compare);
    printf("PRPC_TIMER samples=%u min_ns=%llu median_ns=%llu p95_ns=%llu correction=none\n",
        SAMPLES, (unsigned long long)timer_samples[0],
        (unsigned long long)timer_samples[SAMPLES/2],
        (unsigned long long)timer_samples[(SAMPLES*95+99)/100-1]);
    void *object = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
    assert(object);
    const prpc_plugin *plugin = dlsym(object, "prpc_plugin_v1");
    assert(plugin);
    uint64_t seed = 9;
    prpc_process_config config = {argv[1], argv[2], &seed, sizeof(seed),
                                   5000, callback, NULL};
    const char *paths[] = {"function", "runtime-direct", "process"};
    for (unsigned i = 0; i < 3; i++) {
        run(paths[i], plugin, &config, 0, 0);
        run(paths[i], plugin, &config, 64, 1);
        run(paths[i], plugin, &config, 1024, 1);
        run(paths[i], plugin, &config, 4096, 1);
        run(paths[i], plugin, &config, 0, 2);
    }
    dlclose(object);
    puts("PASS complete-operation benchmark: exact plugin, verified state and outputs, no replay");
}
