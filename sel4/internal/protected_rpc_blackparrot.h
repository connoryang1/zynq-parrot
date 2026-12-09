#ifndef PROTECTED_RPC_BLACKPARROT_H
#define PROTECTED_RPC_BLACKPARROT_H

#include <stdint.h>

#include "protected_rpc.h"

enum {
    PROTECTED_RPC_BLACKPARROT_BIND_THREAD_RESUME = 1u << 0,
    PROTECTED_RPC_BLACKPARROT_BIND_ALLOW_JOIN = 1u << 1,
};

/*
 * Trusted seL4 runtime input. The kernel derives both address spaces, the
 * endpoint badge, slot, token, and hardware context IDs. These values name
 * only the fixed server entry state inside the server's own VSpace.
 */
typedef struct {
    protected_rpc_region_t region;
    uint64_t caller_base;
    uint64_t server_base;
    uint64_t size;
    uint32_t access;
} protected_rpc_blackparrot_region_binding_t;

typedef struct {
    uint64_t server_tcb;
    uint64_t server_entry;
    uint64_t server_sp;
    uint64_t server_gp;
    uint64_t server_tp;
    uint8_t request_words;
    uint8_t reply_words;
    /* Version 1 supports zero or one page-sized, physically shared region. */
    protected_rpc_blackparrot_region_binding_t region;
    uint32_t flags;
} protected_rpc_blackparrot_binding_t;

/*
 * Fixed protected-entry state exported by the trusted server runtime. Service
 * code supplies only its transport-neutral dispatcher configuration; it never
 * reads hardware-installed registers or emits the protected-return CSR.
 */
typedef struct {
    uint64_t server_entry;
    uint64_t server_gp;
    uint64_t server_tp;
    uint32_t binding_flags;
} protected_rpc_blackparrot_server_runtime_t;

/* Lean fixed-entry server: the trusted runtime passes the hardware-installed
 * badge, request metadata and the four words straight to one fast handler,
 * which fills the reply words and returns the reply metadata. Configuration
 * is validated once at preparation instead of on every call. */
typedef uint64_t (*protected_rpc_blackparrot_fast_handler_t)(
    void *cookie, uint64_t caller_badge, uint64_t request_meta,
    uint64_t words[PROTECTED_RPC_MAX_WORDS]);
typedef struct {
    protected_rpc_blackparrot_fast_handler_t handler;
    void *cookie;
} protected_rpc_blackparrot_lean_server_t;
protected_rpc_status_t protected_rpc_blackparrot_server_prepare_lean(
    const protected_rpc_blackparrot_lean_server_t *lean,
    protected_rpc_blackparrot_server_runtime_t *runtime);
/* service and entry must outlive the binding. The adapter converts hardware
 * metadata to the public word API before invoking the handler. */
protected_rpc_status_t protected_rpc_blackparrot_server_prepare_words(
    protected_rpc_word_service_t *service,
    protected_rpc_blackparrot_lean_server_t *entry,
    protected_rpc_blackparrot_server_runtime_t *runtime);

/* Lean client: one call with no message marshalling. Returns the hardware
 * outcome; NOT_STARTED means the service never ran (safe to fall back). */
uint64_t protected_rpc_blackparrot_call_fast(
    uint64_t words[PROTECTED_RPC_MAX_WORDS], uint64_t length,
    uint64_t *reply_meta);

protected_rpc_status_t protected_rpc_blackparrot_server_prepare(
    const protected_rpc_server_config_t *config,
    protected_rpc_blackparrot_server_runtime_t *runtime);

/* Bootstrap storage belongs to the service VSpace and must outlive this
 * fixed-entry binding. The handler runs with the preparing thread's TLS. */
typedef struct {
    uintptr_t thread_pointer;
    const protected_rpc_server_config_t *config;
} protected_rpc_blackparrot_library_entry_t;

protected_rpc_status_t protected_rpc_blackparrot_server_prepare_library(
    const protected_rpc_server_config_t *config,
    protected_rpc_blackparrot_library_entry_t *entry,
    protected_rpc_blackparrot_server_runtime_t *runtime);

/* Opt into a passive resident thread whose reply suspends until the next
 * request. Copy runtime.binding_flags into the trusted BIND configuration. */
protected_rpc_status_t protected_rpc_blackparrot_server_prepare_thread(
    const protected_rpc_server_config_t *config,
    protected_rpc_blackparrot_server_runtime_t *runtime);

#ifdef PROTECTED_RPC_BLACKPARROT_SERVER_TEST_HOOK
protected_rpc_status_t protected_rpc_blackparrot_server_test_dispatch(
    const protected_rpc_server_config_t *config, uint64_t caller_badge,
    uint64_t request_meta, uint64_t words[PROTECTED_RPC_MAX_WORDS],
    uint64_t *reply_meta);
#endif

/*
 * Atomically create/remove the kernel binding and update the caller adapter.
 * The returned kernel token never crosses this trusted-runtime boundary;
 * application code continues to call protected_rpc_call() with its endpoint.
 */
protected_rpc_status_t protected_rpc_blackparrot_bind(
    protected_rpc_endpoint_t endpoint,
    const protected_rpc_blackparrot_binding_t *binding);

/* Participate in an owner-enabled fixed register service using an ordinary
 * badged endpoint with Call rights. No bootstrap arguments or extra caps. */
protected_rpc_status_t protected_rpc_blackparrot_join(protected_rpc_endpoint_t endpoint);

protected_rpc_status_t protected_rpc_blackparrot_unbind(
    protected_rpc_endpoint_t endpoint);

#endif
