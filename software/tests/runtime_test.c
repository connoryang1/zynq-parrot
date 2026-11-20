#include "prpc_process.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>

static prpc_process *active;
static unsigned callbacks, finalized;
static int callback(void *cookie, uint32_t op, const uint64_t in[4], uint64_t out[4])
{
    assert(cookie == &callbacks);
    if (op == 99) { finalized++; return 0; }
    assert(op == 12);
    callbacks++;
    prpc_call nested = {0};
    prpc_result r;
    assert(prpc_process_call(active, &nested, &r) == PRPC_BUSY);
    assert(prpc_process_close(active) == PRPC_BUSY);
    out[0] = in[0] + 10;
    return 0;
}
int main(int argc, char **argv)
{
    assert(argc == 4);
    uint64_t seed = 9;
    prpc_process_config config = {argv[1], argv[2], &seed, sizeof(seed),
                                   1000, callback, &callbacks};
    int init_status;
    int temporary_fd = open("/dev/null", O_RDONLY);
    assert(temporary_fd >= 0);
    int inherited_fd = fcntl(temporary_fd, F_DUPFD, 128);
    close(temporary_fd);
    assert(inherited_fd >= 128);
    assert(prpc_process_open(&active, &config, &init_status) == 0);
    prpc_call leak = {.method = 9, .words = {(uint64_t)inherited_fd}};
    prpc_result leak_result;
    if (inherited_fd > 3) {
        assert(prpc_process_call(active, &leak, &leak_result) == 0 && leak_result.words[0]);
    }
    close(inherited_fd);
    char input[] = "hello world!", output[sizeof(input)];
    memset(output, 0xa5, sizeof(output));
    prpc_call call = {.method = 1, .count = 2, .buffers = {
        {input, sizeof(input), PRPC_IN}, {output, sizeof(output), PRPC_OUT}}};
    prpc_result r;
    assert(prpc_process_call(active, &call, &r) == 0 && !r.service_status);
    assert(!strcmp(output, "HELLO WORLD!") && r.words[1] == 1);
    assert(!strcmp(input, "hello world!"));
    assert(prpc_process_call(active, &call, &r) == 0 && r.words[1] == 2);
    call.method = 3;
    memset(output, 0xa5, sizeof(output));
    assert(prpc_process_call(active, &call, &r) == 0 && r.service_status == 77);
    for (size_t i = 0; i < sizeof(output); i++) assert((unsigned char)output[i] == 0xa5);
    call = (prpc_call){.method = 7};
    assert(prpc_process_call(active, &call, &r) == 0 && r.words[0] == 3);
    call.method = 2; call.words[0] = 15;
    assert(prpc_process_call(active, &call, &r) == 0 && r.words[0] == 25);
    call.method = 8;
    assert(prpc_process_call(active, &call, &r) == 0 && r.service_status == PRPC_UNSUPPORTED);
    assert(callbacks == 9);
    call.method = 6;
    assert(prpc_process_call(active, &call, &r) == 0 && r.service_status == PRPC_NOMEM);
    call.count = 5;
    assert(prpc_process_call(active, &call, &r) == PRPC_INVALID);
    assert(prpc_process_close(active) == 0 && finalized == 1);

    /* Init failures return no handle; a fresh open reconstructs state. */
    seed = UINT64_MAX;
    assert(prpc_process_open(&active, &config, &init_status) == PRPC_COMMITTED_FAILED);
    assert(!active && init_status == 43);
    seed = 7;
    assert(prpc_process_open(&active, &config, &init_status) == 0);
    call = (prpc_call){.method = 7};
    assert(prpc_process_call(active, &call, &r) == 0 && r.words[0] == 0);
    call.method = 4;
    assert(prpc_process_call(active, &call, &r) == PRPC_COMMITTED_FAILED);
    assert(callbacks == 10);
    assert(prpc_process_call(active, &call, &r) == PRPC_REVOKED && callbacks == 10);
    assert(prpc_process_close(active) == 0 && finalized == 1);

    config.timeout_ms = 100;
    assert(prpc_process_open(&active, &config, &init_status) == 0);
    call.method = 5;
    assert(prpc_process_call(active, &call, &r) == PRPC_TIMEOUT);
    assert(prpc_process_call(active, &call, &r) == PRPC_REVOKED);
    assert(prpc_process_close(active) == 0);
    config.worker_path = "/does/not/exist";
    assert(prpc_process_open(&active, &config, &init_status) == PRPC_NOT_STARTED);
    config.worker_path = argv[1]; config.plugin_path = "/does/not/exist.so";
    assert(prpc_process_open(&active, &config, &init_status) == PRPC_COMMITTED_FAILED);
    config.worker_path = argv[3];
    config.plugin_path = argv[2];
    config.timeout_ms = 1000;
    for (unsigned method = 20; method <= 24; method++) {
        assert(prpc_process_open(&active, &config, &init_status) == 0);
        unsigned char untouched = 0xa5;
        call = (prpc_call){.method = method, .count = 1,
            .buffers = {{&untouched, 1, PRPC_OUT}}};
        int rc = prpc_process_call(active, &call, &r);
        assert(rc == PRPC_PROTOCOL || rc == PRPC_COMMITTED_FAILED);
        assert(untouched == 0xa5);
        assert(prpc_process_call(active, &call, &r) == PRPC_REVOKED);
        assert(prpc_process_close(active) == 0);
    }
    config.worker_path = argv[1];
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        close(0); close(1); close(2);
        if (prpc_process_open(&active, &config, &init_status)) _exit(1);
        call = (prpc_call){0};
        if (prpc_process_call(active, &call, &r) || r.words[0] != seed) _exit(2);
        if (prpc_process_close(active)) _exit(3);
        _exit(0);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status));
    puts("PASS native runtime: lifecycle, state, buffers, allocation, callbacks, fault, timeout, no replay");
}
