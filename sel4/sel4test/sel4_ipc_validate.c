/*
 * Ordinary seL4 IPC baseline validation on BlackParrot.
 *
 * Measures per-call round trips for synchronous Call/ReplyRecv between
 * (a) a client and a server in a separate VSpace and (b) two threads that
 * share a VSpace, plus (c) a null kernel entry (seL4_Yield with no peer).
 * With KernelBlackParrotIpcCounters the kernel also reports how many calls
 * completed on the IPC fastpath versus the slowpath, and how many VSpace
 * switches and hardware-ASID flushes occurred, so the baseline cannot
 * silently fall off the fastpath.
 */

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sel4/sel4.h>
#include <sel4utils/process.h>
#include <vka/capops.h>
#include <vka/object.h>

#include "../helpers.h"

#define VAL_WARMUP   16
#define VAL_SAMPLES  512
#define VAL_TOTAL    (VAL_WARMUP + VAL_SAMPLES)
#define VAL_COUNTERS 7

static uint64_t val_samples[VAL_SAMPLES];

static inline uint64_t val_cycles(void)
{
    uint64_t value;
    __asm__ volatile("csrr %0, 0xcc0" : "=r"(value) : : "memory");
    return value;
}

static void val_read_counters(seL4_Word out[VAL_COUNTERS])
{
#ifdef CONFIG_BLACKPARROT_IPC_COUNTERS
    register seL4_Word a0 __asm__("a0") = 0;
    register seL4_Word a1 __asm__("a1");
    register seL4_Word a2 __asm__("a2");
    register seL4_Word a3 __asm__("a3");
    register seL4_Word a4 __asm__("a4");
    register seL4_Word a5 __asm__("a5");
    register seL4_Word a6 __asm__("a6");
    register seL4_Word a7 __asm__("a7") = (seL4_Word)-77;
    __asm__ volatile("ecall"
                     : "+r"(a0), "=r"(a1), "=r"(a2), "=r"(a3), "=r"(a4),
                       "=r"(a5), "=r"(a6)
                     : "r"(a7)
                     : "memory");
    out[0] = a0; out[1] = a1; out[2] = a2; out[3] = a3;
    out[4] = a4; out[5] = a5; out[6] = a6;
#else
    memset(out, 0, sizeof(seL4_Word) * VAL_COUNTERS);
#endif
}

static void val_sort(uint64_t *v, size_t n)
{
    for (size_t i = 1; i < n; i++) {
        uint64_t x = v[i];
        size_t j = i;
        while (j > 0 && v[j - 1] > x) {
            v[j] = v[j - 1];
            j--;
        }
        v[j] = x;
    }
}

static void val_report(const char *name, seL4_Word length,
                       const seL4_Word before[VAL_COUNTERS],
                       const seL4_Word after[VAL_COUNTERS])
{
    uint64_t sum = 0;
    for (size_t i = 0; i < VAL_SAMPLES; i++) {
        sum += val_samples[i];
    }
    val_sort(val_samples, VAL_SAMPLES);
    printf("SEL4_IPCVAL case=%s len=%u samples=%u min=%" PRIu64
           " p10=%" PRIu64 " median=%" PRIu64 " p90=%" PRIu64
           " mean=%" PRIu64
           " fast_call=%lu fast_rr=%lu slow_call=%lu slow_rr=%lu"
           " slow_other=%lu vspace_switch=%lu hw_asid_flush=%lu\n",
           name, (unsigned)length, VAL_SAMPLES, val_samples[0],
           val_samples[VAL_SAMPLES / 10], val_samples[VAL_SAMPLES / 2],
           val_samples[(VAL_SAMPLES * 9) / 10], sum / VAL_SAMPLES,
           (unsigned long)(after[0] - before[0]),
           (unsigned long)(after[1] - before[1]),
           (unsigned long)(after[2] - before[2]),
           (unsigned long)(after[3] - before[3]),
           (unsigned long)(after[4] - before[4]),
           (unsigned long)(after[5] - before[5]),
           (unsigned long)(after[6] - before[6]));
}

/* The server echoes each request's own length, so one helper serves every
 * message-length phase; the sel4test RPC-only image has a single 512 KiB
 * untyped and cannot afford a helper process per phase. */
static int val_server(seL4_Word endpoint, seL4_Word total, seL4_Word unused1,
                      seL4_Word unused2)
{
    (void)unused1;
    (void)unused2;
    seL4_MessageInfo_t request = seL4_Recv(endpoint, NULL);
    for (seL4_Word call = 0; call < total; call++) {
        const seL4_Word length = seL4_MessageInfo_get_length(request);
        seL4_Word acc = 0;
        for (seL4_Word i = 0; i < length; i++) {
            acc += seL4_GetMR(i);
        }
        if (length > 0) {
            seL4_SetMR(0, acc + 1);
        }
        const seL4_MessageInfo_t reply = seL4_MessageInfo_new(0, 0, 0, length);
        if (call + 1 == total) {
            seL4_Reply(reply);
        } else {
            request = seL4_ReplyRecv(endpoint, reply, NULL);
        }
    }
    return SUCCESS;
}

static int val_client(seL4_CPtr endpoint, seL4_Word length, const char *name)
{
    seL4_Word before[VAL_COUNTERS], after[VAL_COUNTERS];
    for (seL4_Word call = 0; call < VAL_TOTAL; call++) {
        seL4_Word expect = 0;
        for (seL4_Word i = 0; i < length; i++) {
            seL4_SetMR(i, call + 3 * i);
            expect += call + 3 * i;
        }
        if (call == VAL_WARMUP) {
            val_read_counters(before);
        }
        const uint64_t start = val_cycles();
        const seL4_MessageInfo_t reply =
            seL4_Call(endpoint, seL4_MessageInfo_new(0, 0, 0, length));
        const uint64_t end = val_cycles();
        if (call >= VAL_WARMUP) {
            val_samples[call - VAL_WARMUP] = end - start;
        }
        test_eq(seL4_MessageInfo_get_length(reply), length);
        if (length > 0) {
            test_eq(seL4_GetMR(0), expect + 1);
        }
    }
    val_read_counters(after);
    val_report(name, length, before, after);
    return sel4test_get_result();
}

static const seL4_Word val_lengths[] = { 0, 1, 4 };
#define VAL_PHASES (sizeof(val_lengths) / sizeof(val_lengths[0]))

static int val_run(env_t env, bool separate_vspace)
{
    helper_thread_t server;
    seL4_CPtr endpoint = vka_alloc_endpoint_leaky(&env->vka);
    test_assert(endpoint != 0);
    seL4_CPtr server_endpoint = endpoint;

    if (separate_vspace) {
        cspacepath_t path;
        create_helper_process(env, &server);
        vka_cspace_make_path(&env->vka, endpoint, &path);
        server_endpoint = sel4utils_copy_path_to_process(&server.process, path);
        test_assert(server_endpoint != (seL4_CPtr)-1);
    } else {
        create_helper_thread(env, &server);
    }
    set_helper_priority(env, &server, OUR_PRIO);
    start_helper(env, &server, (helper_fn_t)val_server, server_endpoint,
                 VAL_TOTAL * VAL_PHASES, 0, 0);
    for (size_t i = 0; i < VAL_PHASES; i++) {
        val_client(endpoint, val_lengths[i],
                   separate_vspace ? "cross-vspace" : "same-vspace");
    }
    test_eq(wait_for_helper(&server), SUCCESS);
    cleanup_helper(env, &server);
    return sel4test_get_result();
}

static int test_sel4_ipc_validate(env_t env)
{
    val_run(env, true);
    val_run(env, false);

    /* Null kernel entry/exit floor: Yield with no other runnable thread. */
    seL4_Word before[VAL_COUNTERS], after[VAL_COUNTERS];
    for (int i = 0; i < VAL_WARMUP; i++) {
        seL4_Yield();
    }
    val_read_counters(before);
    for (size_t i = 0; i < VAL_SAMPLES; i++) {
        const uint64_t start = val_cycles();
        seL4_Yield();
        val_samples[i] = val_cycles() - start;
    }
    val_read_counters(after);
    val_report("yield", 0, before, after);

    /* Back-to-back cycle reads: the measurement floor. */
    for (size_t i = 0; i < VAL_SAMPLES; i++) {
        const uint64_t start = val_cycles();
        val_samples[i] = val_cycles() - start;
    }
    val_read_counters(before);
    memcpy(after, before, sizeof(before));
    val_report("timer-floor", 0, before, after);
    printf("SEL4_IPCVAL_DONE counters=%s stock=%s up_local_fence=%s asid_reuse=%s\n",
           config_set(CONFIG_BLACKPARROT_IPC_COUNTERS) ? "on" : "off",
           config_set(CONFIG_BLACKPARROT_STOCK_IPC) ? "on" : "off",
           config_set(CONFIG_BLACKPARROT_UP_LOCAL_FENCE) ? "on" : "off",
           config_set(CONFIG_BLACKPARROT_ASID_REUSE) ? "on" : "off");
    return sel4test_get_result();
}

DEFINE_TEST(SEL4IPCVAL0001,
            "Ordinary seL4 IPC baseline validation with fastpath counters",
            test_sel4_ipc_validate,
            !config_set(CONFIG_KERNEL_MCS))
