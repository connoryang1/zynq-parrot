#include <stdint.h>
#include <string.h>

#include "blackparrot_rpc_abi.h"
#include "protected_rpc_backend.h"
#include "protected_rpc_blackparrot.h"

/* seL4 schedules and retargets by TCB. Each calling thread needs its own
 * matching userspace lease. The freestanding single-caller probes have no TLS. */
#ifdef PROTECTED_RPC_CLIENT_TLS
#define RPC_CLIENT_STORAGE _Thread_local
#else
#define RPC_CLIENT_STORAGE
#endif
static RPC_CLIENT_STORAGE protected_rpc_endpoint_t bound_endpoint;
static RPC_CLIENT_STORAGE uint64_t bound_token;

static void clear_binding(void)
{
    memset(&bound_endpoint, 0, sizeof(bound_endpoint));
    bound_token = 0;
}

static void retire_binding(void)
{
    /* Keep the endpoint association until kernel UNBIND reaps the faulted
     * descriptor, but make another hardware call or attach impossible. */
    bound_token = 0;
}

static protected_rpc_status_t failure_status(uint64_t meta)
{
    if (!bp_rpc_failure_meta_valid(meta)) {
        return PROTECTED_RPC_BACKEND_ERROR;
    }
    switch (bp_rpc_failure_class(meta)) {
    case BP_RPC_FAILURE_SERVER_FAULT:
        return PROTECTED_RPC_SERVER_FAULT;
    case BP_RPC_FAILURE_CANCELED:
        return PROTECTED_RPC_CANCELED;
    case BP_RPC_FAILURE_UNSPECIFIED:
    case BP_RPC_FAILURE_BACKEND_ERROR:
    default:
        return PROTECTED_RPC_BACKEND_ERROR;
    }
}

#ifdef PROTECTED_RPC_BLACKPARROT_TEST_HOOK
extern uint64_t protected_rpc_blackparrot_arch_call(
    uint64_t token, uint64_t words[BP_RPC_MAX_WORDS], uint64_t request_meta,
    uint64_t *reply_meta);
#elif defined(__riscv) && __riscv_xlen == 64
static uint64_t protected_rpc_blackparrot_arch_call(
    uint64_t token, uint64_t words[BP_RPC_MAX_WORDS], uint64_t request_meta,
    uint64_t *reply_meta)
{
    register uint64_t a0 __asm__("a0") = words[0];
    register uint64_t a1 __asm__("a1") = words[1];
    register uint64_t a2 __asm__("a2") = words[2];
    register uint64_t a3 __asm__("a3") = words[3];
    register uint64_t a4 __asm__("a4") = token;
    register uint64_t a5 __asm__("a5") = request_meta;

    __asm__ volatile(
        "csrrw a4, 0x808, a4"
        : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a4), "+r"(a5)
        :
        : "memory");

    words[0] = a0;
    words[1] = a1;
    words[2] = a2;
    words[3] = a3;
    *reply_meta = a5;
    return a4;
}
#else
#error "BlackParrot protected-RPC backend requires RV64 or its test hook"
#endif

protected_rpc_status_t protected_rpc_blackparrot_attach(
    protected_rpc_endpoint_t endpoint, uint64_t token)
{
    if (endpoint.opaque == 0 || token == 0) {
        return PROTECTED_RPC_INVALID_ARGUMENT;
    }
    if (bound_endpoint.opaque != 0
        && (bound_endpoint.opaque != endpoint.opaque || bound_token != token)) {
        return PROTECTED_RPC_DENIED;
    }
    bound_endpoint = endpoint;
    bound_token = token;
    return PROTECTED_RPC_OK;
}

protected_rpc_status_t protected_rpc_blackparrot_detach(
    protected_rpc_endpoint_t endpoint)
{
    if (bound_endpoint.opaque != endpoint.opaque) {
        return PROTECTED_RPC_REVOKED;
    }
    clear_binding();
    return PROTECTED_RPC_OK;
}

static protected_rpc_word_result_t decode_outcome(uint64_t outcome, uint64_t reply_meta)
{
    switch (outcome) {
    case BP_RPC_OUTCOME_COMPLETED:
        if (!bp_rpc_reply_meta_valid(reply_meta)
            || bp_rpc_reply_status(reply_meta) > PROTECTED_RPC_BACKEND_ERROR) {
            retire_binding();
            return (protected_rpc_word_result_t){PROTECTED_RPC_ATTEMPT_COMMITTED_FAILED,
                                                 PROTECTED_RPC_BACKEND_ERROR};
        }
        return (protected_rpc_word_result_t){PROTECTED_RPC_ATTEMPT_COMPLETED,
                                             (protected_rpc_status_t)bp_rpc_reply_status(reply_meta)};

    case BP_RPC_OUTCOME_NOT_STARTED:
        return (protected_rpc_word_result_t){PROTECTED_RPC_ATTEMPT_FALLBACK_SAFE,
                                             PROTECTED_RPC_UNSUPPORTED};

    case BP_RPC_OUTCOME_REVOKED:
        /* Kernel-side lifetime hooks can revoke without an explicit client
         * UNBIND.  REVOKED is authoritative proof that this token can never
         * start again, so release the local association and permit a fresh
         * kernel binding.  Do not do this for transient NOT_STARTED. */
        clear_binding();
        return (protected_rpc_word_result_t){PROTECTED_RPC_ATTEMPT_FALLBACK_SAFE,
                                             PROTECTED_RPC_REVOKED};

    case BP_RPC_OUTCOME_COMMITTED_FAILED:
        retire_binding();
        return (protected_rpc_word_result_t){PROTECTED_RPC_ATTEMPT_COMMITTED_FAILED,
                                             failure_status(reply_meta)};

    default:
        retire_binding();
        return (protected_rpc_word_result_t){PROTECTED_RPC_ATTEMPT_COMMITTED_FAILED,
                                             PROTECTED_RPC_BACKEND_ERROR};
    }
}

static protected_rpc_status_t blackparrot_try_call(
    protected_rpc_endpoint_t endpoint,
    const protected_rpc_message_t *request,
    protected_rpc_attempt_result_t *result)
{
    result->path = PROTECTED_RPC_PATH_HARDWARE;
    if (!protected_rpc_message_valid(request) || endpoint.opaque == 0) {
        result->disposition = PROTECTED_RPC_ATTEMPT_REJECTED;
        result->status = PROTECTED_RPC_INVALID_ARGUMENT;
        return result->status;
    }
    if (bound_token == 0 || bound_endpoint.opaque != endpoint.opaque) {
        result->disposition = PROTECTED_RPC_ATTEMPT_FALLBACK_SAFE;
        result->status = (bound_token == 0
                          && bound_endpoint.opaque == endpoint.opaque)
                         ? PROTECTED_RPC_REVOKED
                         : PROTECTED_RPC_UNSUPPORTED;
        return result->status;
    }

    uint64_t words[BP_RPC_MAX_WORDS] = {0};
    for (size_t word = 0; word < request->length; word++) {
        words[word] = request->words[word];
    }
    uint64_t reply_meta = 0;
    const uint64_t outcome = protected_rpc_blackparrot_arch_call(
        bound_token, words, bp_rpc_request_meta(request->length), &reply_meta);

    const protected_rpc_word_result_t checked = decode_outcome(outcome, reply_meta);
    result->disposition = checked.disposition;
    result->status = checked.status;
    if (checked.disposition == PROTECTED_RPC_ATTEMPT_COMPLETED) {
        result->reply.length = bp_rpc_reply_length(reply_meta);
        for (size_t word = 0; word < result->reply.length; word++) {
            result->reply.words[word] = words[word];
        }
    }
    return result->status;
}

/* Experiment-only raw client: the same atomic call CSR without the generic
 * client library (options, attempt bookkeeping, struct clearing/copies). */
uint64_t protected_rpc_blackparrot_raw_retries;

/* Experiment: identical call, but the metadata register a5 is written well
 * before the call CSR. Distinguishes a late-a5 capture hazard from any other
 * difference between the raw and generic clients. */
#if !defined(PROTECTED_RPC_BLACKPARROT_TEST_HOOK) && defined(__riscv)
uint64_t protected_rpc_blackparrot_raw_call_early_meta(
    uint64_t words[BP_RPC_MAX_WORDS], uint64_t length)
{
    register uint64_t a5 __asm__("a5") = bp_rpc_request_meta(length);
    register uint64_t a4 __asm__("a4") = bound_token;
    register uint64_t a0 __asm__("a0") = words[0];
    register uint64_t a1 __asm__("a1") = words[1];
    register uint64_t a2 __asm__("a2") = words[2];
    register uint64_t a3 __asm__("a3") = words[3];
    __asm__ volatile(
        "nop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\n"
        "csrrw a4, 0x808, a4"
        : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a4), "+r"(a5)
        :
        : "memory");
    words[0] = a0;
    words[1] = a1;
    words[2] = a2;
    words[3] = a3;
    return a4;
}
#endif

uint64_t protected_rpc_blackparrot_raw_call(uint64_t words[BP_RPC_MAX_WORDS],
                                            uint64_t length)
{
    uint64_t reply_meta = 0;
    const uint64_t saved[BP_RPC_MAX_WORDS] = {words[0], words[1], words[2],
                                              words[3]};
    for (unsigned attempt = 0; attempt < 4096; attempt++) {
        const uint64_t outcome = protected_rpc_blackparrot_arch_call(
            bound_token, words, bp_rpc_request_meta(length), &reply_meta);
        /* NOT_STARTED proves the service never ran: retrying cannot duplicate
         * side effects. Count retries to expose any post-return busy window. */
        if (outcome != BP_RPC_OUTCOME_NOT_STARTED) {
            return outcome;
        }
        __atomic_fetch_add(&protected_rpc_blackparrot_raw_retries, 1, __ATOMIC_RELAXED);
        words[0] = saved[0];
        words[1] = saved[1];
        words[2] = saved[2];
        words[3] = saved[3];
    }
    return BP_RPC_OUTCOME_NOT_STARTED;
}

#if !defined(PROTECTED_RPC_BLACKPARROT_TEST_HOOK) && defined(__riscv)
uint64_t protected_rpc_blackparrot_call_fast(
    uint64_t words[BP_RPC_MAX_WORDS], uint64_t length, uint64_t *reply_meta)
{
    /* Metadata and token are placed first, the payload last, all ahead of
     * the call CSR, matching the generic client's proven register timing. */
    register uint64_t a5 __asm__("a5") = bp_rpc_request_meta((uint8_t)length);
    register uint64_t a4 __asm__("a4") = bound_token;
    register uint64_t a0 __asm__("a0") = words[0];
    register uint64_t a1 __asm__("a1") = words[1];
    register uint64_t a2 __asm__("a2") = words[2];
    register uint64_t a3 __asm__("a3") = words[3];
    __asm__ volatile(
        "nop\nnop\nnop\nnop\n"
        "csrrw a4, 0x808, a4"
        : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a4), "+r"(a5)
        :
        : "memory");
    words[0] = a0;
    words[1] = a1;
    words[2] = a2;
    words[3] = a3;
    *reply_meta = a5;
    return a4;
}
#else
uint64_t protected_rpc_blackparrot_call_fast(
    uint64_t words[BP_RPC_MAX_WORDS], uint64_t length, uint64_t *reply_meta)
{
    return protected_rpc_blackparrot_arch_call(
        bound_token, words, bp_rpc_request_meta((uint8_t)length), reply_meta);
}
#endif

protected_rpc_word_result_t protected_rpc_call_words(
    protected_rpc_endpoint_t endpoint, protected_rpc_message_t *message)
{
    protected_rpc_word_result_t checked;
    uint64_t reply_meta = 0;
    if (!protected_rpc_message_valid(message) || !endpoint.opaque) {
        checked = (protected_rpc_word_result_t){PROTECTED_RPC_ATTEMPT_REJECTED,
                                                PROTECTED_RPC_INVALID_ARGUMENT};
    } else if (!bound_token || endpoint.opaque != bound_endpoint.opaque) {
        checked = (protected_rpc_word_result_t){
            PROTECTED_RPC_ATTEMPT_FALLBACK_SAFE,
            endpoint.opaque == bound_endpoint.opaque ? PROTECTED_RPC_REVOKED
                                                     : PROTECTED_RPC_UNSUPPORTED};
    } else {
        for (size_t word = message->length; word < PROTECTED_RPC_MAX_WORDS; word++) {
            message->words[word] = 0;
        }
        uint64_t outcome = protected_rpc_blackparrot_call_fast(
            message->words, message->length, &reply_meta);
        checked = decode_outcome(outcome, reply_meta);
    }
    if (message) {
        message->length = checked.disposition == PROTECTED_RPC_ATTEMPT_COMPLETED
                          ? bp_rpc_reply_length(reply_meta) : 0;
        for (size_t word = message->length; word < PROTECTED_RPC_MAX_WORDS; word++) {
            message->words[word] = 0;
        }
    }
    return checked;
}

const protected_rpc_backend_t protected_rpc_hardware_backend = {
    .try_call = blackparrot_try_call,
};
