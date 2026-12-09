#include <stdint.h>
#include <string.h>

#include "blackparrot_rpc_abi.h"
#include "protected_rpc_blackparrot.h"
#include "protected_rpc_runtime.h"

static protected_rpc_status_t dispatch_protected_call(
    const protected_rpc_server_config_t *config, uint64_t caller_badge,
    uint64_t request_meta, uint64_t words[PROTECTED_RPC_MAX_WORDS],
    uint64_t *reply_meta)
{
    if (words == NULL || reply_meta == NULL) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }

    protected_rpc_message_t request = {0};
    protected_rpc_message_t reply = {0};
    protected_rpc_status_t status = PROTECTED_RPC_INVALID_ARGUMENT;
    if (bp_rpc_request_meta_valid(request_meta)) {
        request.length = bp_rpc_request_length(request_meta);
        request.words[0] = request.length >= 1 ? words[0] : 0;
        request.words[1] = request.length >= 2 ? words[1] : 0;
        request.words[2] = request.length >= 3 ? words[2] : 0;
        request.words[3] = request.length >= 4 ? words[3] : 0;
        status = protected_rpc_dispatch(
            config, caller_badge, &request, &reply);
    }

    words[0] = reply.length >= 1 ? reply.words[0] : 0;
    words[1] = reply.length >= 2 ? reply.words[1] : 0;
    words[2] = reply.length >= 3 ? reply.words[2] : 0;
    words[3] = reply.length >= 4 ? reply.words[3] : 0;
    *reply_meta = bp_rpc_reply_meta(reply.length, (uint8_t)status);
    return status;
}

#ifdef PROTECTED_RPC_BLACKPARROT_SERVER_TEST_HOOK
static void protected_rpc_blackparrot_server_entry(void)
{
}

static void protected_rpc_blackparrot_library_entry(void)
{
}

static void protected_rpc_blackparrot_lean_entry(void)
{
}

static void protected_rpc_blackparrot_thread_entry(void)
{
}

protected_rpc_status_t protected_rpc_blackparrot_server_test_dispatch(
    const protected_rpc_server_config_t *config, uint64_t caller_badge,
    uint64_t request_meta, uint64_t words[PROTECTED_RPC_MAX_WORDS],
    uint64_t *reply_meta)
{
    return dispatch_protected_call(
        config, caller_badge, request_meta, words, reply_meta);
}
#elif defined(__riscv) && __riscv_xlen == 64
/* A single protected-reply instruction serves both entry modes. Fixed-entry
 * mode never resumes this frame; thread mode returns here with the next
 * request in the hardware-replaced argument registers. */
static void __attribute__((noinline)) protected_reply_receive(
    uint64_t words[PROTECTED_RPC_MAX_WORDS], uint64_t reply_meta,
    uint64_t *request_meta)
{
    register uint64_t a0 __asm__("a0") = words[0];
    register uint64_t a1 __asm__("a1") = words[1];
    register uint64_t a2 __asm__("a2") = words[2];
    register uint64_t a3 __asm__("a3") = words[3];
    register uint64_t a5 __asm__("a5") = reply_meta;
    __asm__ volatile(
        "csrw 0x809, a0"
        : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a5)
        :
        : "memory");

    words[0] = a0;
    words[1] = a1;
    words[2] = a2;
    words[3] = a3;
    *request_meta = a5;
}

static inline __attribute__((always_inline, noreturn)) void fixed_dispatch(
    uint64_t word0, uint64_t word1, uint64_t word2, uint64_t word3,
    uint64_t caller_badge, uint64_t request_meta,
    const protected_rpc_server_config_t *config)
{
    uint64_t words[PROTECTED_RPC_MAX_WORDS] = {
        word0, word1, word2, word3,
    };
    uint64_t reply_meta;
    (void)dispatch_protected_call(
        config, caller_badge, request_meta, words, &reply_meta);
    protected_reply_receive(words, reply_meta, &request_meta);
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static void __attribute__((noreturn, noinline, used))
protected_rpc_blackparrot_fixed_call(
    uint64_t word0, uint64_t word1, uint64_t word2, uint64_t word3,
    uint64_t caller_badge, uint64_t request_meta)
{
    protected_rpc_server_config_t *config;
    __asm__ volatile("mv %0, tp" : "=r"(config));

    fixed_dispatch(word0, word1, word2, word3, caller_badge, request_meta, config);
}

static void __attribute__((noreturn, noinline, used))
protected_rpc_blackparrot_library_call(
    uint64_t word0, uint64_t word1, uint64_t word2, uint64_t word3,
    uint64_t caller_badge, uint64_t request_meta,
    const protected_rpc_server_config_t *config)
{
    fixed_dispatch(word0, word1, word2, word3, caller_badge, request_meta, config);
}

_Static_assert(offsetof(protected_rpc_blackparrot_library_entry_t, thread_pointer) == 0
               && offsetof(protected_rpc_blackparrot_library_entry_t, config) == 8,
               "RV64 library bootstrap layout");
static void __attribute__((naked, used, aligned(64)))
protected_rpc_blackparrot_library_entry(void)
{
    /* Both loads use the worker's address translation. Restore the psABI
     * thread pointer before the first C instruction can access TLS. */
    __asm__ volatile("ld a6, 8(tp)\nld tp, 0(tp)\nmv a4, s1\n"
                     "j protected_rpc_blackparrot_library_call");
}

static void __attribute__((naked, used, aligned(64)))
protected_rpc_blackparrot_server_entry(void)
{
    __asm__ volatile("mv a4, s1\nj protected_rpc_blackparrot_fixed_call");
}

static void __attribute__((noreturn, noinline, used))
protected_rpc_blackparrot_lean_call(
    uint64_t word0, uint64_t word1, uint64_t word2, uint64_t word3,
    uint64_t caller_badge, uint64_t request_meta)
{
    const protected_rpc_blackparrot_lean_server_t *lean;
    __asm__ volatile("mv %0, tp" : "=r"(lean));
    uint64_t words[PROTECTED_RPC_MAX_WORDS] = {word0, word1, word2, word3};
    const uint64_t reply_meta =
        lean->handler(lean->cookie, caller_badge, request_meta, words);
    protected_reply_receive(words, reply_meta, &request_meta);
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static void __attribute__((naked, used, aligned(64)))
protected_rpc_blackparrot_lean_entry(void)
{
    __asm__ volatile("mv a4, s1\nj protected_rpc_blackparrot_lean_call");
}

static void __attribute__((noreturn, noinline, used))
protected_rpc_blackparrot_thread_loop(
    uint64_t word0, uint64_t word1, uint64_t word2, uint64_t word3,
    uint64_t caller_badge, uint64_t request_meta)
{
    const protected_rpc_server_config_t *config;
    __asm__ volatile("mv %0, tp" : "=r"(config));
    uint64_t words[PROTECTED_RPC_MAX_WORDS] = {word0, word1, word2, word3};
    for (;;) {
        uint64_t reply_meta;
        (void)dispatch_protected_call(
            config, caller_badge, request_meta, words, &reply_meta);
        protected_reply_receive(words, reply_meta, &request_meta);
    }
}

/* Capture the installed badge before a C prologue can use callee-saved s1.
 * Metadata is already the sixth ABI argument (a5); the first four are payload.
 * TP is ABI-reserved and supplies the installed runtime configuration. */
static void __attribute__((naked, used, aligned(64)))
protected_rpc_blackparrot_thread_entry(void)
{
    __asm__ volatile("mv a4, s1\nj protected_rpc_blackparrot_thread_loop");
}
#else
#error "BlackParrot protected-RPC server runtime requires RV64 or its test hook"
#endif

protected_rpc_status_t protected_rpc_blackparrot_server_prepare(
    const protected_rpc_server_config_t *config,
    protected_rpc_blackparrot_server_runtime_t *runtime)
{
    if (runtime == NULL) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    memset(runtime, 0, sizeof(*runtime));
    if (config == NULL || config->handler == NULL) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }

    uintptr_t global_pointer;
#ifdef PROTECTED_RPC_BLACKPARROT_SERVER_TEST_HOOK
    global_pointer = UINT64_C(0x4750);
#else
    __asm__ volatile("mv %0, gp" : "=r"(global_pointer));
#endif
    runtime->server_entry =
        (uint64_t)(uintptr_t)protected_rpc_blackparrot_server_entry;
    runtime->server_gp = global_pointer;
    runtime->server_tp = (uint64_t)(uintptr_t)config;
    return PROTECTED_RPC_OK;
}

protected_rpc_status_t protected_rpc_blackparrot_server_prepare_library(
    const protected_rpc_server_config_t *config,
    protected_rpc_blackparrot_library_entry_t *entry,
    protected_rpc_blackparrot_server_runtime_t *runtime)
{
    if (!entry) {
        if (runtime) memset(runtime, 0, sizeof(*runtime));
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    protected_rpc_status_t status = protected_rpc_blackparrot_server_prepare(config, runtime);
    if (status != PROTECTED_RPC_OK) return status;
#ifdef PROTECTED_RPC_BLACKPARROT_SERVER_TEST_HOOK
    entry->thread_pointer = UINT64_C(0x5450);
#else
    __asm__ volatile("mv %0, tp" : "=r"(entry->thread_pointer));
#endif
    entry->config = config;
    runtime->server_tp = (uintptr_t)entry;
    runtime->server_entry = (uintptr_t)protected_rpc_blackparrot_library_entry;
    return PROTECTED_RPC_OK;
}

protected_rpc_status_t protected_rpc_blackparrot_server_prepare_thread(
    const protected_rpc_server_config_t *config,
    protected_rpc_blackparrot_server_runtime_t *runtime)
{
    protected_rpc_status_t status =
        protected_rpc_blackparrot_server_prepare(config, runtime);
    if (status == PROTECTED_RPC_OK) {
        runtime->server_entry =
            (uint64_t)(uintptr_t)protected_rpc_blackparrot_thread_entry;
        runtime->binding_flags = PROTECTED_RPC_BLACKPARROT_BIND_THREAD_RESUME;
    }
    return status;
}

protected_rpc_status_t protected_rpc_blackparrot_server_prepare_lean(
    const protected_rpc_blackparrot_lean_server_t *lean,
    protected_rpc_blackparrot_server_runtime_t *runtime)
{
    if (runtime == NULL) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    memset(runtime, 0, sizeof(*runtime));
    if (lean == NULL || lean->handler == NULL) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    uintptr_t global_pointer;
#ifdef PROTECTED_RPC_BLACKPARROT_SERVER_TEST_HOOK
    global_pointer = UINT64_C(0x4750);
#else
    __asm__ volatile("mv %0, gp" : "=r"(global_pointer));
#endif
    runtime->server_entry =
        (uint64_t)(uintptr_t)protected_rpc_blackparrot_lean_entry;
    runtime->server_gp = global_pointer;
    runtime->server_tp = (uint64_t)(uintptr_t)lean;
    return PROTECTED_RPC_OK;
}

static uint64_t dispatch_words(
    void *cookie, uint64_t caller_badge, uint64_t request_meta,
    uint64_t words[PROTECTED_RPC_MAX_WORDS])
{
    const protected_rpc_word_service_t *service = cookie;
    protected_rpc_message_t message = {0};
    protected_rpc_status_t status = PROTECTED_RPC_INVALID_ARGUMENT;
    if (bp_rpc_request_meta_valid(request_meta)) {
        message.length = bp_rpc_request_length(request_meta);
        for (size_t i = 0; i < message.length; i++) {
            message.words[i] = words[i];
        }
        status = service->handler(service->cookie, caller_badge, &message);
        if (!protected_rpc_message_valid(&message)
            || (unsigned)status > PROTECTED_RPC_BACKEND_ERROR) {
            status = PROTECTED_RPC_BACKEND_ERROR;
            message.length = 0;
        }
    }
    for (size_t i = 0; i < PROTECTED_RPC_MAX_WORDS; i++) {
        words[i] = i < message.length ? message.words[i] : 0;
    }
    return bp_rpc_reply_meta(message.length, status);
}

protected_rpc_status_t protected_rpc_blackparrot_server_prepare_words(
    protected_rpc_word_service_t *service,
    protected_rpc_blackparrot_lean_server_t *entry,
    protected_rpc_blackparrot_server_runtime_t *runtime)
{
    if (!entry || !service || !service->handler) {
        return protected_rpc_blackparrot_server_prepare_lean(NULL, runtime);
    }
    *entry = (protected_rpc_blackparrot_lean_server_t){
        .handler = dispatch_words, .cookie = service,
    };
    return protected_rpc_blackparrot_server_prepare_lean(entry, runtime);
}
