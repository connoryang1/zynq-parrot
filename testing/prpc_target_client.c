#include "prpc_blackparrot.h"
#include "prpc_layout.h"
#include <stdalign.h>
#include <string.h>
#define SAMPLES 16
#ifndef PRPC_TARGET_BYTES
#define PRPC_TARGET_BYTES 64
#endif
#define REPORT ((volatile uint64_t *)PRPC_CALLER_REPORT)
extern const prpc_plugin prpc_plugin_v1;
static alignas(max_align_t) unsigned char persistent[4096], scratch[8192];
static prpc_server direct = {.plugin = &prpc_plugin_v1, .context = {
    .persistent = {persistent, sizeof(persistent), 0},
    .scratch = {scratch, sizeof(scratch), 0}}};
static prpc_blackparrot binding = {.capability = 1, .shared = (void *)PRPC_CALLER_SHARED,
                                    .shared_size = PRPC_SHARED_SIZE};
static inline uint64_t cycle(void)
{
    uint64_t value;
    __asm__ volatile("csrr %0, 0xcc0" : "=r"(value) : : "memory");
    return value;
}
static void sort(uint64_t *a)
{
    for (unsigned i = 1; i < SAMPLES; i++) {
        uint64_t value = a[i];
        unsigned j = i;
        while (j && a[j-1] > value) { a[j] = a[j-1]; j--; }
        a[j] = value;
    }
}
static void __attribute__((noreturn)) finish(uint64_t verdict)
{
    REPORT[0] = verdict;
    __asm__ volatile("ecall\n1: j 1b" : : : "memory");
    __builtin_unreachable();
}
#define CHECK(x) do { if (!(x)) finish(__LINE__); } while (0)
void __attribute__((section(".text.prpc_image_entry"), noreturn)) prpc_image_entry(void)
{
    uint64_t seed = 9;
    prpc_packet init = {.abi = PRPC_WIRE_ABI, .kind = PRPC_INIT, .used = 8};
    memcpy(init.data, &seed, 8);
    uint64_t begin = cycle();
    CHECK(prpc_blackparrot_exchange(&binding, &init) == 0 && !init.service_status);
    REPORT[1] = cycle() - begin;
    prpc_dispatch(&direct, &init);
    CHECK(!init.status && !init.service_status);
    unsigned char input[PRPC_TARGET_BYTES], output[PRPC_TARGET_BYTES];
    memset(input, 'a', sizeof(input));
    prpc_call call = {.method = 1, .count = 2, .buffers = {
        {input, sizeof(input), PRPC_IN}, {output, sizeof(output), PRPC_OUT}}};
    prpc_result result;
    uint64_t protected_cycles[SAMPLES], direct_cycles[SAMPLES];
    for (unsigned i = 0; i <= SAMPLES; i++) {
        begin = cycle();
        CHECK(prpc_blackparrot_call(&binding, &call, &result) == 0 && !result.service_status);
        uint64_t elapsed = cycle() - begin;
        if (!i) REPORT[2] = elapsed;
        else protected_cycles[i-1] = elapsed;
        CHECK(result.words[1] == i+1);
        uint64_t hash = seed;
        for (unsigned j = 0; j < sizeof(output); j++) {
            CHECK(output[j] == 'A');
            hash = hash * 33 + output[j];
        }
        CHECK(result.words[0] == hash);
        prpc_packet packet;
        begin = cycle();
        CHECK(prpc_pack(&call, &packet) == 0);
        prpc_dispatch(&direct, &packet);
        CHECK(prpc_unpack(&call, &packet, &result) == 0 && !result.service_status);
        elapsed = cycle() - begin;
        if (i) direct_cycles[i-1] = elapsed;
        CHECK(result.words[1] == i+1 && result.words[0] == hash);
    }
    sort(protected_cycles); sort(direct_cycles);
    REPORT[3] = protected_cycles[SAMPLES/2];
    REPORT[4] = protected_cycles[SAMPLES-1];
    REPORT[5] = direct_cycles[SAMPLES/2];
    REPORT[6] = direct_cycles[SAMPLES-1];
    call.method = 3; memset(output, 0xa5, sizeof(output));
    CHECK(prpc_blackparrot_call(&binding, &call, &result) == 0 && result.service_status == 77);
    for (unsigned j = 0; j < sizeof(output); j++) CHECK(output[j] == 0xa5);
    call = (prpc_call){.method = 7};
    CHECK(prpc_blackparrot_call(&binding, &call, &result) == 0 && result.words[0] == SAMPLES + 2);
    call.method = 6;
    CHECK(prpc_blackparrot_call(&binding, &call, &result) == 0 && result.service_status == PRPC_NOMEM);
    call.method = 2;
    CHECK(prpc_blackparrot_call(&binding, &call, &result) == 0 && result.service_status == PRPC_UNSUPPORTED);
    /* Existing v2 hardware fault completion quarantines the pair. */
    call.method = 4;
    CHECK(prpc_blackparrot_call(&binding, &call, &result) == PRPC_COMMITTED_FAILED);
    CHECK(prpc_blackparrot_call(&binding, &call, &result) == PRPC_REVOKED);
    finish(UINT64_C(0x5052504350415353));
}

_Static_assert(PRPC_TARGET_BYTES > 0 && PRPC_TARGET_BYTES <= 2048, "target buffer capacity");
