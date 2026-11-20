#ifndef PRPC_BENCHMARK_REPORT_H
#define PRPC_BENCHMARK_REPORT_H
#include <stdint.h>
#define PRPC_BENCH_SAMPLES 128u
#define PRPC_BENCH_ROWS 40u
#define PRPC_BENCH_PASS UINT64_C(0x5052504342454e43)
typedef struct {
    uint64_t fixture, mode, calls, samples, input, output;
    uint64_t init, first, min, median, p95, max, arena;
    uint64_t raw[PRPC_BENCH_SAMPLES];
} prpc_benchmark_row;
typedef struct {
    uint64_t verdict, count, config;
    prpc_benchmark_row rows[PRPC_BENCH_ROWS];
} prpc_benchmark_report;
#endif
