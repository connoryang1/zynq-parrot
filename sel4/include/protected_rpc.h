#ifndef PROTECTED_RPC_H
#define PROTECTED_RPC_H

#include <stddef.h>
#include <stdint.h>

/*
 * Backend-neutral synchronous protected-RPC API.
 *
 * Endpoint and region values are opaque, kernel-issued authority.  They are
 * never a hardware context number, SATP, entry PC, or virtual address.
 */

#define PROTECTED_RPC_MAX_WORDS 4u
#define PROTECTED_RPC_BUFFER_WORDS 3u

typedef struct {
    uint64_t opaque;
} protected_rpc_endpoint_t;

typedef struct {
    uint64_t opaque;
} protected_rpc_region_t;

typedef struct {
    uint8_t length;
    uint64_t words[PROTECTED_RPC_MAX_WORDS];
} protected_rpc_message_t;

/*
 * A shared buffer is identified by a binding-scoped region name plus a byte
 * range. It consumes three message words when encoded. The opaque value is a
 * name, not a pointer or independent authority: endpoint authority, validated
 * mappings, and the server-side region table establish access. Permissions
 * and direction are fixed at binding time, so message data cannot widen them.
 */
typedef struct {
    protected_rpc_region_t region;
    uint64_t offset;
    uint64_t length;
} protected_rpc_buffer_ref_t;

typedef enum {
    PROTECTED_RPC_ROUTE_AUTO = 0,
    PROTECTED_RPC_ROUTE_SOFTWARE,
    PROTECTED_RPC_ROUTE_HARDWARE,
} protected_rpc_route_t;

typedef enum {
    PROTECTED_RPC_PATH_NONE = 0,
    PROTECTED_RPC_PATH_SOFTWARE,
    PROTECTED_RPC_PATH_HARDWARE,
} protected_rpc_path_t;

typedef enum {
    PROTECTED_RPC_OK = 0,
    PROTECTED_RPC_INVALID_ARGUMENT,
    PROTECTED_RPC_DENIED,
    PROTECTED_RPC_REVOKED,
    PROTECTED_RPC_UNSUPPORTED,
    PROTECTED_RPC_SERVER_FAULT,
    PROTECTED_RPC_CANCELED,
    PROTECTED_RPC_BACKEND_ERROR,
} protected_rpc_status_t;

typedef struct {
    protected_rpc_route_t route;
} protected_rpc_call_options_t;

typedef struct {
    protected_rpc_status_t status;
    protected_rpc_path_t path;
    protected_rpc_message_t reply;
} protected_rpc_call_result_t;

/*
 * Execute one synchronous request.  AUTO may use software only when a
 * hardware attempt reports that the service has definitely not begun.
 * HARDWARE never silently falls back, which makes matched tests auditable.
 * When result is non-NULL it is initialized on every return; validation
 * failures set INVALID_ARGUMENT, PATH_NONE, and an empty reply.
 */
protected_rpc_status_t protected_rpc_call(
    protected_rpc_endpoint_t endpoint,
    const protected_rpc_message_t *request,
    const protected_rpc_call_options_t *options,
    protected_rpc_call_result_t *result);

typedef enum {
    /* Service definitely did not begin; the caller may choose another transport. */
    PROTECTED_RPC_ATTEMPT_FALLBACK_SAFE = 0,

    /* Service completed and reply is valid. */
    PROTECTED_RPC_ATTEMPT_COMPLETED,

    /* Service did not begin, but policy/arguments forbid fallback. */
    PROTECTED_RPC_ATTEMPT_REJECTED,

    /* Service crossed its commit point and failed; it must never be retried. */
    PROTECTED_RPC_ATTEMPT_COMMITTED_FAILED,
} protected_rpc_attempt_disposition_t;

typedef struct {
    protected_rpc_attempt_disposition_t disposition;
    protected_rpc_status_t status;
} protected_rpc_word_result_t;

/* Try one bounded register call on a bound endpoint. Set the request length
 * (0..4) and initialize that many words. On completion, message holds the reply.
 * On other outcomes it is cleared. This entry never falls back or retries.
 * Keep the original request if the caller intends to handle FALLBACK_SAFE. */
protected_rpc_word_result_t protected_rpc_call_words(
    protected_rpc_endpoint_t endpoint, protected_rpc_message_t *message);

/* A fixed-entry service receives the kernel-installed caller badge and the
 * request words. Set the reply length and words before returning the service
 * status. Exclude undeclared words from both request and reply. */
typedef protected_rpc_status_t (*protected_rpc_word_handler_t)(
    void *cookie, uint64_t caller_badge, protected_rpc_message_t *message);

typedef struct {
    protected_rpc_word_handler_t handler;
    void *cookie;
} protected_rpc_word_service_t;

/* Authenticated per-call state owned by the transport runtime. Handlers may
 * pass it to accessors and buffer resolution but cannot construct or inspect
 * its trusted region-table representation. */
typedef struct protected_rpc_call_context protected_rpc_call_context_t;

uint64_t protected_rpc_caller_badge(
    const protected_rpc_call_context_t *context);

typedef enum {
    PROTECTED_RPC_ACCESS_READ = 1u << 0,
    PROTECTED_RPC_ACCESS_WRITE = 1u << 1,
} protected_rpc_access_t;

typedef struct {
    void *data;
    uint64_t length;
} protected_rpc_buffer_view_t;

/*
 * Resolve a reference using the service's local mapping.  The runtime checks
 * the region generation, complete byte range, and binding-time permissions;
 * service code must never cast the opaque region value into a pointer.  A
 * non-NULL view is cleared on every failure. A malformed or ambiguous trusted
 * region table returns BACKEND_ERROR rather than selecting an arbitrary map.
 */
protected_rpc_status_t protected_rpc_resolve_buffer(
    const protected_rpc_call_context_t *context,
    protected_rpc_buffer_ref_t ref,
    protected_rpc_access_t required_access,
    protected_rpc_buffer_view_t *view);

typedef protected_rpc_status_t (*protected_rpc_handler_t)(
    const protected_rpc_call_context_t *context,
    const protected_rpc_message_t *request,
    protected_rpc_message_t *reply,
    void *cookie);

typedef struct {
    protected_rpc_region_t region;
    void *local_base;
    uint64_t size;
    uint32_t access;
} protected_rpc_region_binding_t;

typedef struct {
    protected_rpc_handler_t handler;
    void *cookie;
    const protected_rpc_region_binding_t *regions;
    size_t region_count;

    /* Zero serves forever; a finite count is useful for tests and teardown. */
    uint64_t max_requests;
} protected_rpc_server_config_t;

/*
 * Run the same handler body behind either a seL4 ReplyRecv loop or a protected
 * hardware entry/return stub.  The runtime, not the handler, owns reply
 * authority and continuation state. Region names must be nonzero and unique;
 * every region must have a non-NULL, nonempty, non-wrapping local range and a
 * nonempty subset of PROTECTED_RPC_ACCESS_READ/WRITE permissions.
 */
protected_rpc_status_t protected_rpc_serve(
    protected_rpc_endpoint_t endpoint,
    const protected_rpc_server_config_t *config);

static inline int protected_rpc_message_valid(
    const protected_rpc_message_t *message)
{
    return message != NULL && message->length <= PROTECTED_RPC_MAX_WORDS;
}

static inline int protected_rpc_buffer_range_valid(
    uint64_t region_size, const protected_rpc_buffer_ref_t *ref)
{
    return ref != NULL && ref->offset <= region_size
           && ref->length <= region_size - ref->offset;
}

static inline int protected_rpc_encode_buffer(
    protected_rpc_message_t *message, size_t first_word,
    protected_rpc_buffer_ref_t ref)
{
    if (!protected_rpc_message_valid(message)
        || first_word > PROTECTED_RPC_MAX_WORDS - PROTECTED_RPC_BUFFER_WORDS) {
        return 0;
    }

    for (size_t word = message->length; word < first_word; word++) {
        message->words[word] = 0;
    }
    message->words[first_word] = ref.region.opaque;
    message->words[first_word + 1] = ref.offset;
    message->words[first_word + 2] = ref.length;
    if (message->length < first_word + PROTECTED_RPC_BUFFER_WORDS) {
        message->length = (uint8_t)(first_word + PROTECTED_RPC_BUFFER_WORDS);
    }
    return 1;
}

static inline int protected_rpc_decode_buffer(
    const protected_rpc_message_t *message, size_t first_word,
    protected_rpc_buffer_ref_t *ref)
{
    if (ref != NULL) {
        *ref = (protected_rpc_buffer_ref_t){0};
    }
    if (!protected_rpc_message_valid(message) || ref == NULL
        || first_word > message->length
        || message->length - first_word < PROTECTED_RPC_BUFFER_WORDS) {
        return 0;
    }

    ref->region.opaque = message->words[first_word];
    ref->offset = message->words[first_word + 1];
    ref->length = message->words[first_word + 2];
    return 1;
}

#endif
