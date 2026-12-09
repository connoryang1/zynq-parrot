/* SPDX-License-Identifier: GPL-2.0-only */

#ifdef BP_RPC_KERNEL_TEST_HOOK
#include "protected_rpc_kernel_mock.h"
#else
#include <api/syscall.h>
#include <arch/machine.h>
#include <kernel/vspace.h>
#include <model/statedata.h>
#include <object/endpoint.h>
#include <object/tcb.h>
#include <plat/machine/blackparrot_rpc_abi.h>
#include <plat/machine/rpc.h>
#include <plat/machine/ipcvariant.h>
#endif

#ifndef BP_HW_ASID_MASK
/* Implemented satp ASID bits on BlackParrot (asid_width = 1). */
#define BP_HW_ASID_MASK 1u
#endif

/* BlackParrot reports mvendorid zero, selecting the first SBI vendor ID. */
#define BP_RPC_SBI_EXTENSION_ID BP_RPC_SBI_VENDOR_BASE

typedef struct bp_rpc_sbi_ret {
    long error;
    long value;
} bp_rpc_sbi_ret_t;

typedef struct bp_rpc_binding {
    endpoint_t *endpoint;
    tcb_t *caller;
    tcb_t *server;
    asid_t caller_asid;
    asid_t server_asid;
    word_t token;
    word_t region_token;
    word_t region_ppn;
    word_t region_caller_base;
    word_t region_server_base;
    word_t region_size;
    word_t region_access;
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    word_t server_arguments[BP_RPC_SEL4_BIND_ARGUMENTS];
#endif
} bp_rpc_binding_t;

static bp_rpc_binding_t bp_rpc_binding;
static word_t bp_rpc_generation;

#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
/* Several callers share one prepared resident server. The hardware holds one
 * live caller identity; the kernel retargets it at kernel exit to the thread
 * about to run, or parks it under an identity no address space can present.
 * bp_rpc_binding.token always names the identity live in hardware. */
#define BP_RPC_MAX_CLIENTS 4
#define BP_RPC_PARKED (-1)
typedef struct bp_rpc_client {
    tcb_t *tcb;
    asid_t asid;
    word_t satp;
    word_t badge;
    word_t token;
} bp_rpc_client_t;
static bp_rpc_client_t bp_rpc_clients[BP_RPC_MAX_CLIENTS];
static int bp_rpc_live = BP_RPC_PARKED;
#endif

static word_t bp_rpc_next_token(void)
{
    if (++bp_rpc_generation == 0) {
        bp_rpc_generation++;
    }
    return bp_rpc_generation;
}

static bp_rpc_sbi_ret_t bp_rpc_sbi_call5(word_t operation, word_t arg0,
                                         word_t arg1, word_t arg2,
                                         word_t arg3, word_t arg4);

static bp_rpc_sbi_ret_t bp_rpc_sbi_call(word_t operation, word_t arg0,
                                        word_t arg1, word_t arg2)
{
    return bp_rpc_sbi_call5(operation, arg0, arg1, arg2, 0, 0);
}

static bp_rpc_sbi_ret_t bp_rpc_sbi_call5(word_t operation, word_t arg0,
                                         word_t arg1, word_t arg2,
                                         word_t arg3, word_t arg4)
{
#ifdef BP_RPC_KERNEL_TEST_HOOK
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    extern bp_rpc_sbi_ret_t bp_rpc_test_sbi_call6(word_t, word_t, word_t, word_t,
                                                  word_t, word_t);
    return bp_rpc_test_sbi_call6(operation, arg0, arg1, arg2, arg3, arg4);
#else
    extern bp_rpc_sbi_ret_t bp_rpc_test_sbi_call(word_t, word_t, word_t, word_t);
    (void)arg3;
    (void)arg4;
    return bp_rpc_test_sbi_call(operation, arg0, arg1, arg2);
#endif
#else
    register word_t a0 asm("a0") = arg0;
    register word_t a1 asm("a1") = arg1;
    register word_t a2 asm("a2") = arg2;
    register word_t a3 asm("a3") = arg3;
    register word_t a4 asm("a4") = arg4;
    register word_t a6 asm("a6") = operation;
    register word_t a7 asm("a7") = BP_RPC_SBI_EXTENSION_ID;

    asm volatile("ecall"
                 : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a4)
                 : "r"(a6), "r"(a7)
                 : "memory");
    return (bp_rpc_sbi_ret_t) {
        .error = (long)a0,
        .value = (long)a1,
    };
#endif
}

static bool_t bp_rpc_tcb_satp(tcb_t *tcb, word_t *satp_value,
                              asid_t *asid_value, pte_t **root_value)
{
    cap_t root_cap = TCB_PTR_CTE_PTR(tcb, tcbVTable)->cap;
    if (cap_get_capType(root_cap) != cap_page_table_cap
        || !cap_page_table_cap_get_capPTIsMapped(root_cap)) {
        return false;
    }

    asid_t asid = cap_page_table_cap_get_capPTMappedASID(root_cap);
    if (asid == asidInvalid) {
        return false;
    }
    pte_t *root = PTE_PTR(cap_page_table_cap_get_capPTBasePtr(root_cap));
    findVSpaceForASID_ret_t found = findVSpaceForASID(asid);
    if (found.status != EXCEPTION_NONE || found.vspace_root != root) {
        /* A copied page-table cap retains its mapped fields after the ASID is
         * deleted. Never let that stale metadata revive a retired VSpace. */
        return false;
    }
    satp_t satp = satp_new(SATP_MODE, asid,
                           addrFromPPtr(root) >> seL4_PageBits);
    *satp_value = satp.words[0];
    *asid_value = asid;
    if (root_value != NULL) {
        *root_value = root;
    }
    return true;
}

static bool_t bp_rpc_user_mapping(pte_t *root, word_t address,
                                  bool_t readable, bool_t executable,
                                  bool_t writable)
{
    lookupPTSlot_ret_t lookup = lookupPTSlot(root, address);
    pte_t *pte = lookup.ptSlot;
    bool_t leaf = pte_ptr_get_read(pte) || pte_ptr_get_write(pte)
                  || pte_ptr_get_execute(pte);
    return pte_ptr_get_valid(pte) && leaf && pte_ptr_get_user(pte)
           && (!readable || pte_ptr_get_read(pte))
           && (!executable || pte_ptr_get_execute(pte))
           && (!writable || pte_ptr_get_write(pte));
}

static bool_t bp_rpc_user_4k_mapping(pte_t *root, word_t address,
                                     bool_t writable, word_t *ppn)
{
    lookupPTSlot_ret_t lookup = lookupPTSlot(root, address);
    pte_t *pte = lookup.ptSlot;
    bool_t leaf = pte_ptr_get_read(pte) || pte_ptr_get_write(pte)
                  || pte_ptr_get_execute(pte);
    if (lookup.ptBitsLeft != seL4_PageBits || !pte_ptr_get_valid(pte)
        || !leaf || !pte_ptr_get_user(pte) || !pte_ptr_get_read(pte)
        || (writable && !pte_ptr_get_write(pte))) {
        return false;
    }
    *ppn = pte_ptr_get_ppn(pte);
    return true;
}

static void bp_rpc_reply_word(word_t value)
{
    tcb_t *thread = NODE_STATE(ksCurThread);
    word_t *ipc_buffer = lookupIPCBuffer(true, thread);
    setRegister(thread, badgeRegister, 0);
    unsigned int length = setMR(thread, ipc_buffer, 0, value);
    setRegister(thread, msgInfoRegister, wordFromMessageInfo(
                    seL4_MessageInfo_new(0, 0, 0, length)));
    setThreadState(thread, ThreadState_Running);
}

static exception_t bp_rpc_error(word_t type)
{
    current_syscall_error.type = type;
    return EXCEPTION_SYSCALL_ERROR;
}

static void bp_rpc_revoke(void)
{
    if (bp_rpc_binding.token == 0) {
        return;
    }
    bp_rpc_sbi_ret_t result = bp_rpc_sbi_call(
        BP_RPC_SBI_QUERY, 0, bp_rpc_binding.token, 0);
    if (result.error != 0
        || (result.value != BP_RPC_CONTROL_OK
            && result.value != BP_RPC_CONTROL_FAULTED)) {
        fail("BlackParrot protected RPC query invariant failed");
    }
    if (result.value == BP_RPC_CONTROL_FAULTED) {
        bp_rpc_fault_record_v1_t record;
        result = bp_rpc_sbi_call(BP_RPC_SBI_READ_FAULT, 0,
                                 bp_rpc_binding.token, (word_t)&record);
        /* The token authenticates the snapshot. A faulting PC need not be an
         * admissible entry address: an instruction fault can itself result
         * from jumping outside the user range, including noncanonical PCs. */
        if (result.error != 0 || result.value != BP_RPC_CONTROL_OK
            || (record.cause >> (wordBits - 1)) != 0) {
            fail("BlackParrot protected RPC fault-record invariant failed");
        }
    }
    result = bp_rpc_sbi_call(
        BP_RPC_SBI_REVOKE, 0, bp_rpc_binding.token, 0);
    if (result.error != 0 || result.value != BP_RPC_CONTROL_OK) {
        fail("BlackParrot protected RPC revocation invariant failed");
    }
    bp_rpc_binding = (bp_rpc_binding_t) {0};
#ifdef CONFIG_BLACKPARROT_ASID_REUSE
    bp_hw_asid_unpin_all();
#endif
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    for (int i = 0; i < BP_RPC_MAX_CLIENTS; i++) {
        bp_rpc_clients[i] = (bp_rpc_client_t) {0};
    }
    bp_rpc_live = BP_RPC_PARKED;
#endif
}

#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
static word_t bp_rpc_parked_satp(void)
{
    /* Sv39 with root PPN zero: no seL4 VSpace root lives there. */
    return satp_new(SATP_MODE, 0, 0).words[0];
}

/* Returns false if hardware refused (faulted or busy); the caller revokes. */
static bool_t bp_rpc_retarget_to(int target)
{
    word_t token, satp, badge;
    if (target == BP_RPC_PARKED) {
        token = bp_rpc_next_token();
        satp = bp_rpc_parked_satp();
        badge = 0;
    } else {
        token = bp_rpc_clients[target].token;
        satp = bp_rpc_clients[target].satp;
        badge = bp_rpc_clients[target].badge;
    }
    bp_rpc_sbi_ret_t result = bp_rpc_sbi_call5(
        BP_RPC_SBI_RETARGET, 0, bp_rpc_binding.token, token, satp, badge);
    if (result.error != 0 || result.value != BP_RPC_CONTROL_OK) {
        return false;
    }
    bp_rpc_binding.token = token;
    bp_rpc_live = target;
    return true;
}

static int bp_rpc_client_of(tcb_t *tcb)
{
    for (int i = 0; i < BP_RPC_MAX_CLIENTS; i++) {
        if (bp_rpc_clients[i].tcb != NULL && bp_rpc_clients[i].tcb == tcb) {
            return i;
        }
    }
    return BP_RPC_PARKED;
}

static bool_t bp_rpc_has_clients(void)
{
    for (int i = 0; i < BP_RPC_MAX_CLIENTS; i++) {
        if (bp_rpc_clients[i].tcb != NULL) {
            return true;
        }
    }
    return false;
}

/* Remove one client. The last client tears the binding down; a live client
 * is parked first so its token can never start again. */
static void bp_rpc_remove_client(int index)
{
    /* An endpoint-only delegation ends with the trusted owner's lease. */
    if ((bp_rpc_binding.server_arguments[4] & BP_RPC_SEL4_COUNTS_ALLOW_JOIN)
        && bp_rpc_clients[index].tcb == bp_rpc_binding.caller) {
        bp_rpc_revoke();
        return;
    }
    if (bp_rpc_live == index && !bp_rpc_retarget_to(BP_RPC_PARKED)) {
        bp_rpc_revoke();
        return;
    }
    bp_rpc_clients[index] = (bp_rpc_client_t) {0};
    if (!bp_rpc_has_clients()) {
        bp_rpc_revoke();
    }
}
#endif


/* This is a synchronous execution lease on the caller's current scheduling
 * interval, not a second schedulable server thread. Equal priority/domain and
 * no bound notifications keep that narrower contract explicit. */
static bool_t bp_rpc_pair_eligible(tcb_t *caller, tcb_t *server,
                                   endpoint_t *endpoint)
{
    tcb_queue_t queue = ep_ptr_get_queue(endpoint);
    return caller != server
           && caller->tcbPriority == server->tcbPriority
           && caller->tcbDomain == server->tcbDomain
           && caller->tcbBoundNotification == NULL
           && server->tcbBoundNotification == NULL
           && endpoint_ptr_get_state(endpoint) == EPState_Recv
           && queue.head == server && queue.end == server
           && thread_state_get_tsType(server->tcbState)
              == ThreadState_BlockedOnReceive
           && EP_PTR(thread_state_get_blockingObject(server->tcbState))
              == endpoint;
}

#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
/* The server and its bootstrap state always come from the installed lease. */
static exception_t bp_rpc_add_caller(cap_t endpoint_cap)
{
    tcb_t *caller = NODE_STATE(ksCurThread);
    tcb_t *server = bp_rpc_binding.server;
    endpoint_t *endpoint = EP_PTR(cap_endpoint_cap_get_capEPPtr(endpoint_cap));
    int slot = BP_RPC_PARKED;
    for (int i = 0; i < BP_RPC_MAX_CLIENTS; i++) {
        if (bp_rpc_clients[i].tcb == NULL) {
            slot = i;
            break;
        }
    }
    word_t client_satp, server_satp_check;
    asid_t client_asid, server_asid_check;
    pte_t *client_root, *server_root_check;
    if (bp_rpc_binding.region_token != 0 ||
        (bp_rpc_binding.server_arguments[4] & BP_RPC_SEL4_COUNTS_THREAD_RESUME) ||
        bp_rpc_binding.endpoint != endpoint
        || slot == BP_RPC_PARKED
        || bp_rpc_client_of(caller) != BP_RPC_PARKED
        || !bp_rpc_pair_eligible(caller, server, endpoint)
        || !bp_rpc_tcb_satp(caller, &client_satp, &client_asid, &client_root)
        || !bp_rpc_tcb_satp(server, &server_satp_check, &server_asid_check,
                            &server_root_check)
        || client_root == server_root_check) {
        return bp_rpc_error(seL4_DeleteFirst);
    }
#ifdef CONFIG_BLACKPARROT_ASID_REUSE
    client_satp = satp_new(SATP_MODE, 0,
                           addrFromPPtr(client_root) >> seL4_PageBits).words[0];
#else
    if (((client_asid ^ server_asid_check) & BP_HW_ASID_MASK) == 0) {
        userError("BlackParrot RPC bind: client and server share a hardware ASID");
        return bp_rpc_error(seL4_IllegalOperation);
    }
#endif
    bp_rpc_clients[slot] = (bp_rpc_client_t) {
        .tcb = caller,
        .asid = client_asid,
        .satp = client_satp,
        .badge = cap_endpoint_cap_get_capEPBadge(endpoint_cap),
        .token = bp_rpc_next_token(),
    };
    /* Kernel exit retargets the live identity to this caller. */
    bp_rpc_reply_word(bp_rpc_clients[slot].token);
    return EXCEPTION_NONE;
}
#endif

static exception_t bp_rpc_bind(word_t length, cap_t endpoint_cap,
                               word_t *buffer)
{
#if defined(CONFIG_KERNEL_MCS) || defined(ENABLE_SMP_SUPPORT)
    /* No donation, budgets, cross-core exclusion, or migration protocol. */
    return bp_rpc_error(seL4_IllegalOperation);
#endif
    if ((length != BP_RPC_SEL4_BIND_ARGUMENTS
         && length != BP_RPC_SEL4_BIND_REGION_ARGUMENTS)
        || current_extra_caps.excaprefs[0] == NULL) {
        return bp_rpc_error(seL4_TruncatedMessage);
    }
    cap_t server_cap = current_extra_caps.excaprefs[0]->cap;
    if (cap_get_capType(server_cap) != cap_thread_cap) {
        current_syscall_error.invalidCapNumber = 1;
        return bp_rpc_error(seL4_InvalidCapability);
    }
    endpoint_t *endpoint = EP_PTR(cap_endpoint_cap_get_capEPPtr(endpoint_cap));
    tcb_t *caller = NODE_STATE(ksCurThread);
    tcb_t *server = TCB_PTR(cap_thread_cap_get_capTCBPtr(server_cap));
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    if (bp_rpc_binding.token != 0) {
        if (server != bp_rpc_binding.server || length != BP_RPC_SEL4_BIND_ARGUMENTS) {
            return bp_rpc_error(seL4_DeleteFirst);
        }
        for (unsigned i = 0; i < BP_RPC_SEL4_BIND_ARGUMENTS; i++) {
            if (getSyscallArg(i, buffer) != bp_rpc_binding.server_arguments[i]) {
                return bp_rpc_error(seL4_DeleteFirst);
            }
        }
        return bp_rpc_add_caller(endpoint_cap);
    }
#else
    if (bp_rpc_binding.token != 0) {
        return bp_rpc_error(seL4_DeleteFirst);
    }
#endif
    tcb_queue_t queue = ep_ptr_get_queue(endpoint);
    if (endpoint_ptr_get_state(endpoint) != EPState_Recv) {
        userError("BlackParrot RPC bind: endpoint is not in receive state");
        return bp_rpc_error(seL4_IllegalOperation);
    }
    if (queue.head != server || queue.end != server) {
        userError("BlackParrot RPC bind: server is not the endpoint's sole receiver");
        return bp_rpc_error(seL4_IllegalOperation);
    }
    if (thread_state_get_tsType(server->tcbState)
        != ThreadState_BlockedOnReceive) {
        userError("BlackParrot RPC bind: server is not blocked on receive");
        return bp_rpc_error(seL4_IllegalOperation);
    }
    if (EP_PTR(thread_state_get_blockingObject(server->tcbState))
        != endpoint) {
        userError("BlackParrot RPC bind: server is blocked on another endpoint");
        return bp_rpc_error(seL4_IllegalOperation);
    }
    if (!bp_rpc_pair_eligible(caller, server, endpoint)) {
        userError("BlackParrot RPC bind: incompatible scheduling policy");
        return bp_rpc_error(seL4_IllegalOperation);
    }

    word_t caller_satp, server_satp;
    asid_t caller_asid, server_asid;
    pte_t *caller_root, *server_root;
    if (!bp_rpc_tcb_satp(caller, &caller_satp, &caller_asid, &caller_root)) {
        userError("BlackParrot RPC bind: caller address space is invalid");
        return bp_rpc_error(seL4_IllegalOperation);
    }
    if (!bp_rpc_tcb_satp(server, &server_satp, &server_asid, &server_root)) {
        userError("BlackParrot RPC bind: server address space is invalid");
        return bp_rpc_error(seL4_IllegalOperation);
    }
    if (caller_root == server_root) {
        userError("BlackParrot RPC bind: caller and server address spaces are not distinct");
        return bp_rpc_error(seL4_IllegalOperation);
    }
#ifdef CONFIG_BLACKPARROT_ASID_REUSE
    /* The protected switch changes SATP without a TLB flush, so caller and
     * server need distinct hardware ASIDs for the whole binding: caller slot
     * 0, server slot 1. The slots are pinned only at commit (below), after
     * every validation, so a rejected bind never leaves a slot pinned. */
    caller_satp = satp_new(SATP_MODE, 0, addrFromPPtr(caller_root) >> seL4_PageBits).words[0];
    server_satp = satp_new(SATP_MODE, 1, addrFromPPtr(server_root) >> seL4_PageBits).words[0];
#else
    if (((caller_asid ^ server_asid) & BP_HW_ASID_MASK) == 0) {
        /* Equal implemented ASID bits would let the server hit the caller's
         * TLB entries (and vice versa) across a flush-free protected switch. */
        userError("BlackParrot RPC bind: caller and server share a hardware ASID");
        return bp_rpc_error(seL4_IllegalOperation);
    }
#endif

    word_t counts = getSyscallArg(4, buffer);
    uint8_t request_words = counts;
    uint8_t reply_words = counts >> 8;
    bool_t thread_resume = (counts & BP_RPC_SEL4_COUNTS_THREAD_RESUME) != 0;
    word_t allowed_counts = UINT64_C(0xffff) | BP_RPC_SEL4_COUNTS_THREAD_RESUME;
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    if (!thread_resume && length == BP_RPC_SEL4_BIND_ARGUMENTS) {
        allowed_counts |= BP_RPC_SEL4_COUNTS_ALLOW_JOIN;
    }
#endif
    if ((counts & ~allowed_counts) != 0
        || request_words > BP_RPC_MAX_WORDS
        || reply_words > BP_RPC_MAX_WORDS) {
        current_syscall_error.invalidArgumentNumber = 4;
        return bp_rpc_error(seL4_InvalidArgument);
    }

    const word_t new_token = bp_rpc_next_token();
    bp_rpc_descriptor_v2_t descriptor = {
        .version = thread_resume ? BP_RPC_ABI_VERSION_V3 : BP_RPC_ABI_VERSION_V2,
        .size = BP_RPC_DESCRIPTOR_V2_SIZE,
        .flags = BP_RPC_DESCRIPTOR_FLAG_FAULT_COMPLETION
                 | (thread_resume ? BP_RPC_DESCRIPTOR_FLAG_THREAD_RESUME : 0),
        .slot = 0,
        .request_words = request_words,
        .reply_words = reply_words,
        .token = new_token,
        .caller_satp = caller_satp,
        .server_satp = server_satp,
        .server_entry = getSyscallArg(0, buffer),
        .server_sp = getSyscallArg(1, buffer),
        .server_gp = getSyscallArg(2, buffer),
        .server_tp = getSyscallArg(3, buffer),
        .caller_badge = cap_endpoint_cap_get_capEPBadge(endpoint_cap),
        .caller_context = 0,
        .server_context = 1,
    };
#if defined(CONFIG_BLACKPARROT_RPC_BUDGET_UNITS) && CONFIG_BLACKPARROT_RPC_BUDGET_UNITS > 0
    /* Hardware call budget: a stuck server is unwound as a synchronous fault
     * (cause 10) instead of holding the core with interrupts deferred. */
    descriptor.reserved0 = CONFIG_BLACKPARROT_RPC_BUDGET_UNITS;
#endif
    if (!bp_rpc_descriptor_v2_valid(&descriptor)
        && !bp_rpc_descriptor_v3_valid(&descriptor)) {
        return bp_rpc_error(seL4_InvalidArgument);
    }
    if (!bp_rpc_user_mapping(server_root, descriptor.server_entry,
                             false, true, false)
        || !bp_rpc_user_mapping(server_root, descriptor.server_sp - 1,
                                true, false, true)
        || (descriptor.server_gp != 0
            && !bp_rpc_user_mapping(server_root, descriptor.server_gp,
                                    true, false, false))
        || (descriptor.server_tp != 0
            && !bp_rpc_user_mapping(server_root, descriptor.server_tp,
                                    true, false, false))) {
        return bp_rpc_error(seL4_FailedLookup);
    }

    word_t region_token = 0;
    word_t region_ppn = 0;
    word_t region_caller_base = 0;
    word_t region_server_base = 0;
    word_t region_size = 0;
    word_t region_access = 0;
    if (length == BP_RPC_SEL4_BIND_REGION_ARGUMENTS) {
        region_token = getSyscallArg(5, buffer);
        region_caller_base = getSyscallArg(6, buffer);
        region_server_base = getSyscallArg(7, buffer);
        region_size = getSyscallArg(8, buffer);
        region_access = getSyscallArg(9, buffer);
        if (region_token == 0 || region_size != BIT(seL4_PageBits)
            || !IS_ALIGNED(region_caller_base, seL4_PageBits)
            || !IS_ALIGNED(region_server_base, seL4_PageBits)
            || region_access == 0
            || (region_access & ~(BP_RPC_REGION_ACCESS_READ
                                  | BP_RPC_REGION_ACCESS_WRITE)) != 0) {
            current_syscall_error.invalidArgumentNumber = 5;
            return bp_rpc_error(seL4_InvalidArgument);
        }

        word_t caller_ppn, server_ppn;
        bool_t server_writable = region_access & BP_RPC_REGION_ACCESS_WRITE;
        if (!bp_rpc_user_4k_mapping(caller_root, region_caller_base,
                                    true, &caller_ppn)
            || !bp_rpc_user_4k_mapping(server_root, region_server_base,
                                       server_writable, &server_ppn)
            || caller_ppn != server_ppn) {
            return bp_rpc_error(seL4_FailedLookup);
        }
        region_ppn = caller_ppn;
    }

#ifdef CONFIG_BLACKPARROT_ASID_REUSE
#ifndef CONFIG_BLACKPARROT_RPC_RETARGET
    if (!bp_hw_asid_pin(caller_asid, 0)) {
        userError("BlackParrot RPC bind: caller hardware ASID unavailable");
        return bp_rpc_error(seL4_IllegalOperation);
    }
#endif
    if (!bp_hw_asid_pin(server_asid, 1)) {
        bp_hw_asid_unpin_all();
        userError("BlackParrot RPC bind: server hardware ASID unavailable");
        return bp_rpc_error(seL4_IllegalOperation);
    }
    if (NODE_STATE(ksCurThread) == caller) {
        /* The live SATP must match the descriptor's caller SATP exactly. */
        write_satp(caller_satp);
    }
#endif
    bp_rpc_sbi_ret_t result = bp_rpc_sbi_call(
        BP_RPC_SBI_INSTALL, (word_t)&descriptor, 0, 0);
    if (result.error != 0 || (word_t)result.value != descriptor.token) {
        userError("BlackParrot RPC bind: firmware descriptor installation failed (error %ld, value %ld, token %llu)",
                  result.error, result.value,
                  (unsigned long long)descriptor.token);
#ifdef CONFIG_BLACKPARROT_ASID_REUSE
        bp_hw_asid_unpin_all();
#endif
        return bp_rpc_error(seL4_IllegalOperation);
    }

    bp_rpc_binding = (bp_rpc_binding_t) {
        .endpoint = endpoint,
        .caller = caller,
        .server = server,
        .caller_asid = caller_asid,
        .server_asid = server_asid,
        .token = descriptor.token,
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
        .server_arguments = {descriptor.server_entry, descriptor.server_sp,
                             descriptor.server_gp, descriptor.server_tp, counts},
#endif
        .region_token = region_token,
        .region_ppn = region_ppn,
        .region_caller_base = region_caller_base,
        .region_server_base = region_server_base,
        .region_size = region_size,
        .region_access = region_access,
    };
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    bp_rpc_clients[0] = (bp_rpc_client_t) {
        .tcb = caller,
        .asid = caller_asid,
        .satp = caller_satp,
        .badge = descriptor.caller_badge,
        .token = descriptor.token,
    };
    bp_rpc_live = 0;
#endif
    bp_rpc_reply_word(descriptor.token);
    return EXCEPTION_NONE;
}

bool_t bp_rpc_is_endpoint_invocation(word_t label)
{
    return label == BP_RPC_SEL4_BIND_LABEL
           || label == BP_RPC_SEL4_UNBIND_LABEL || label == BP_RPC_SEL4_JOIN_LABEL;
}

exception_t bp_rpc_decode_endpoint_invocation(word_t label, word_t length,
                                               cap_t endpoint_cap, bool_t call,
                                               word_t *buffer)
{
    if (!call) {
        return bp_rpc_error(seL4_IllegalOperation);
    }
    if (label == BP_RPC_SEL4_JOIN_LABEL) {
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
        if (length != 0 || current_extra_caps.excaprefs[0] != NULL) {
            return bp_rpc_error(seL4_InvalidArgument);
        }
        if (!cap_endpoint_cap_get_capCanSend(endpoint_cap)
            || !(cap_endpoint_cap_get_capCanGrant(endpoint_cap)
                 || cap_endpoint_cap_get_capCanGrantReply(endpoint_cap))) {
            current_syscall_error.invalidCapNumber = 0;
            return bp_rpc_error(seL4_InvalidCapability);
        }
        if (bp_rpc_binding.token != 0
            && (bp_rpc_binding.server_arguments[4] & BP_RPC_SEL4_COUNTS_ALLOW_JOIN)) {
            return bp_rpc_add_caller(endpoint_cap);
        }
#endif
        return bp_rpc_error(seL4_IllegalOperation);
    }
    if (label == BP_RPC_SEL4_BIND_LABEL) {
        return bp_rpc_bind(length, endpoint_cap, buffer);
    }
    endpoint_t *endpoint = EP_PTR(cap_endpoint_cap_get_capEPPtr(endpoint_cap));
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    int client = bp_rpc_client_of(NODE_STATE(ksCurThread));
    if (bp_rpc_binding.token == 0 || bp_rpc_binding.endpoint != endpoint
        || client == BP_RPC_PARKED) {
        return bp_rpc_error(seL4_IllegalOperation);
    }
    bp_rpc_remove_client(client);
#else
    if (bp_rpc_binding.token == 0 || bp_rpc_binding.endpoint != endpoint
        || bp_rpc_binding.caller != NODE_STATE(ksCurThread)) {
        return bp_rpc_error(seL4_IllegalOperation);
    }
    bp_rpc_revoke();
#endif
    bp_rpc_reply_word(BP_RPC_CONTROL_OK);
    return EXCEPTION_NONE;
}

void bp_rpc_finalise_endpoint(endpoint_t *endpoint)
{
    if (bp_rpc_binding.endpoint == endpoint) {
        bp_rpc_revoke();
    }
}

void bp_rpc_cap_change(cap_t cap)
{
    /* Revoke can have no descendants to finalise, and move/rotate need not
     * finalise any cap. End the conservative lease before those operations
     * change endpoint authority; the global record is not an MDB child. */
    if (cap_get_capType(cap) == cap_endpoint_cap) {
        bp_rpc_finalise_endpoint(EP_PTR(cap_endpoint_cap_get_capEPPtr(cap)));
    }
}

void bp_rpc_finalise_tcb(tcb_t *tcb)
{
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    if (bp_rpc_binding.token == 0) {
        return;
    }
    if (bp_rpc_binding.server == tcb) {
        bp_rpc_revoke();
        return;
    }
    int client = bp_rpc_client_of(tcb);
    if (client != BP_RPC_PARKED) {
        bp_rpc_remove_client(client);
    }
#else
    if (bp_rpc_binding.caller == tcb || bp_rpc_binding.server == tcb) {
        bp_rpc_revoke();
    }
#endif
}

void bp_rpc_tcb_vspace_change(tcb_t *tcb)
{
    bp_rpc_finalise_tcb(tcb);
}

void bp_rpc_kernel_exit(void)
{
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    if (bp_rpc_binding.token == 0) {
        return;
    }
    /* Only the bound, still-eligible caller about to run may present a live
     * identity; every other thread (including a same-VSpace sibling) runs
     * with the descriptor parked. Retarget only when the identity changes. */
    tcb_t *current = NODE_STATE(ksCurThread);
    int desired = bp_rpc_client_of(current);
    if (desired != BP_RPC_PARKED
        && !bp_rpc_pair_eligible(current, bp_rpc_binding.server,
                                 bp_rpc_binding.endpoint)) {
        desired = BP_RPC_PARKED;
    }
    /* Parking changes the hardware generation and discards a suspended
     * continuation. End a passive binding explicitly before that happens. */
    if (desired != bp_rpc_live &&
        ((bp_rpc_binding.server_arguments[4] & BP_RPC_SEL4_COUNTS_THREAD_RESUME)
         || !bp_rpc_retarget_to(desired))) {
        bp_rpc_revoke();
    }
    return;
#endif
    if (bp_rpc_binding.token != 0
        && (NODE_STATE(ksCurThread) != bp_rpc_binding.caller
            || !bp_rpc_pair_eligible(bp_rpc_binding.caller,
                                      bp_rpc_binding.server,
                                      bp_rpc_binding.endpoint))) {
        /* Both ordinary and fastpath returns reach this before sret. The
         * hardware checks SATP, not a seL4 TCB identity: revoke before even a
         * same-VSpace sibling can run. Never resurrect this generation when
         * the original caller is scheduled again. Kernel entry cannot race an
         * active protected continuation, which defers maskable interrupts. */
        bp_rpc_revoke();
    }
}

void bp_rpc_revoke_asid(asid_t asid)
{
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    if (bp_rpc_binding.token == 0) {
        return;
    }
    if (bp_rpc_binding.server_asid == asid) {
        bp_rpc_revoke();
        return;
    }
    for (int i = 0; i < BP_RPC_MAX_CLIENTS && bp_rpc_binding.token != 0; i++) {
        if (bp_rpc_clients[i].tcb != NULL && bp_rpc_clients[i].asid == asid) {
            bp_rpc_remove_client(i);
        }
    }
    return;
#endif
    if ((bp_rpc_binding.token != 0)
        && (bp_rpc_binding.caller_asid == asid
            || bp_rpc_binding.server_asid == asid)) {
        bp_rpc_revoke();
    }
}

void bp_rpc_revoke_asid_pool(asid_t asid_base)
{
#ifdef CONFIG_BLACKPARROT_RPC_RETARGET
    if (bp_rpc_binding.token == 0) {
        return;
    }
    if (ASID_HIGH(bp_rpc_binding.server_asid) == ASID_HIGH(asid_base)) {
        bp_rpc_revoke();
        return;
    }
    for (int i = 0; i < BP_RPC_MAX_CLIENTS && bp_rpc_binding.token != 0; i++) {
        if (bp_rpc_clients[i].tcb != NULL
            && ASID_HIGH(bp_rpc_clients[i].asid) == ASID_HIGH(asid_base)) {
            bp_rpc_remove_client(i);
        }
    }
    return;
#endif
    if ((bp_rpc_binding.token != 0)
        && (ASID_HIGH(bp_rpc_binding.caller_asid) == ASID_HIGH(asid_base)
            || ASID_HIGH(bp_rpc_binding.server_asid) == ASID_HIGH(asid_base))) {
        bp_rpc_revoke();
    }
}
