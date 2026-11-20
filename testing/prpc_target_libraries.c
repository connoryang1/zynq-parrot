#include "prpc_blackparrot.h"
#include "prpc_layout.h"
#include "prpc_benchmark_report.h"
#include "../software/tests/library_workloads.h"
#include <stdalign.h>
#include <string.h>
#ifndef PRPC_BENCH_LIBRARY_ID
#error "select a real library for the test image"
#endif
extern const prpc_plugin prpc_plugin_v1;
static alignas(max_align_t) unsigned char persistent[65536], scratch[65536];
static prpc_blackparrot binding = {.capability = 1, .shared = (void *)PRPC_CALLER_SHARED,
                                    .shared_size = PRPC_SHARED_SIZE};
static uint64_t cycle(void)
{
    uint64_t c;
    __asm__ volatile("csrr %0, 0xcc0" : "=r"(c) : : "memory");
    return c;
}
static void sort(uint64_t *a, unsigned n)
{
    for (unsigned i = 1; i < n; i++) {
        uint64_t value = a[i]; unsigned j = i;
        while (j && a[j-1] > value) { a[j] = a[j-1]; j--; }
        a[j] = value;
    }
}
static void __attribute__((noreturn)) finish(prpc_benchmark_report *report, uint64_t verdict)
{
    report->verdict = verdict;
    __asm__ volatile("ecall\n1: j 1b" : : : "memory");
    __builtin_unreachable();
}
#define CHECK(x) do { if (!(x)) finish(report, __LINE__); } while (0)
void __attribute__((section(".text.prpc_image_entry"), noreturn)) prpc_image_entry(void)
{
    prpc_benchmark_report *report = (void *)PRPC_CALLER_REPORT;
    uint64_t config = report->config;
    unsigned samples = config & 255u;
    unsigned all_sizes = (config >> 8) & 1u;
    unsigned modes = (config >> 16) & 63u;
    CHECK(samples && samples <= PRPC_BENCH_SAMPLES && modes);
    report->count = 0;
    prpc_packet init = {.abi = PRPC_WIRE_ABI, .kind = PRPC_INIT};
    uint64_t begin = cycle();
    CHECK(prpc_blackparrot_exchange(&binding, &init) == 0 && !init.service_status);
    uint64_t hardware_init = cycle() - begin;
    unsigned char output[4096];
    for (size_t index = 0; index < prpc_library_fixture_count; index++) {
        const prpc_fixture *fixture = &prpc_library_fixtures[index];
        if (fixture->library != PRPC_BENCH_LIBRARY_ID ||
            (!all_sizes && (fixture->input_size > 100 || fixture->output_size > 64))) continue;
        for (unsigned mode = 0; mode < 6; mode++) {
            if (!(modes & (1u << mode))) continue;
            CHECK(report->count < PRPC_BENCH_ROWS);
            prpc_benchmark_row *row = &report->rows[report->count++];
            row->fixture = index; row->mode = mode; row->calls = prpc_library_call_count(fixture);
            row->samples = samples; row->input = fixture->input_size; row->output = fixture->output_size;
            prpc_direct direct;
            prpc_client client;
            if (mode < 2) {
                begin = cycle();
                CHECK(!prpc_direct_initialize(&direct, &prpc_plugin_v1, mode == 0,
                    persistent, sizeof(persistent), scratch, sizeof(scratch)));
                row->init = cycle() - begin;
                client = prpc_direct_client(&direct);
            } else {
                binding.flags = mode == 2 || mode == 4 ? PRPC_BP_STAGED : 0;
                if (mode >= 4) binding.flags |= PRPC_BP_PACKED;
                client = prpc_blackparrot_client(&binding);
                row->init = hardware_init;
            }
            uint64_t sorted[PRPC_BENCH_SAMPLES];
            prpc_result result;
            for (unsigned sample = 0; sample <= samples; sample++) {
                memset(output, 0xa5, sizeof(output));
                begin = cycle();
                int rc = prpc_library_operation(&client, fixture, output, &result);
                uint64_t elapsed = cycle() - begin;
                CHECK(!rc && prpc_library_verify(fixture, output, &result));
                if (!sample) row->first = elapsed;
                else row->raw[sample-1] = sorted[sample-1] = elapsed;
            }
            sort(sorted, samples);
            row->min = sorted[0]; row->median = sorted[samples/2];
            row->p95 = sorted[(samples*95+99)/100-1]; row->max = sorted[samples-1];
            row->arena = fixture->library == LIB_ZLIB ? result.words[3] : 0;
            if (mode < 2) prpc_direct_close(&direct);
        }
    }
    prpc_packet close = {.abi = PRPC_WIRE_ABI, .kind = PRPC_CLOSE};
    CHECK(!prpc_blackparrot_exchange(&binding, &close));
    finish(report, PRPC_BENCH_PASS);
}
_Static_assert(sizeof(prpc_benchmark_report) <= PRPC_SHARED_SIZE - PRPC_REPORT_OFFSET,
               "benchmark report exceeds its shared region");
