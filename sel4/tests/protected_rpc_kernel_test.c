/* Execute the actual kernel adapter; replace only seL4 objects and SBI I/O. */
#define BP_RPC_KERNEL_TEST_HOOK
#include "../platform/blackparrot/kernel/rpc.c"
#include <stdio.h>
#include <string.h>

tcb_t *ksCurThread;
__typeof__(current_syscall_error) current_syscall_error;
__typeof__(current_extra_caps) current_extra_caps;
pte_t *test_roots[4];

static tcb_t caller, server, sibling, idle;
static endpoint_t endpoint;
static cte_t server_cap;
static pte_t caller_root, server_root;
static cap_t endpoint_cap;
static word_t arguments[10];
static word_t installed_token, fault_pc, fault_cause;
static unsigned installs, queries, fault_reads, revokes;
static bool_t faulted;
static bp_rpc_descriptor_v2_t installed_descriptor;

bp_rpc_sbi_ret_t bp_rpc_test_sbi_call(word_t op, word_t a0,
                                      word_t token, word_t a2)
{
    if (op == BP_RPC_SBI_INSTALL) {
        const bp_rpc_descriptor_v2_t *d = (void *)a0;
        assert(installed_token == 0);
        assert(bp_rpc_descriptor_v2_valid(d) || bp_rpc_descriptor_v3_valid(d));
        installed_descriptor = *d;
        installed_token = d->token;
        installs++;
        return (bp_rpc_sbi_ret_t){0, installed_token};
    }
    assert(token == installed_token && token != 0);
    if (op == BP_RPC_SBI_QUERY) {
        queries++;
        return (bp_rpc_sbi_ret_t){0, faulted ? BP_RPC_CONTROL_FAULTED
                                            : BP_RPC_CONTROL_OK};
    }
    if (op == BP_RPC_SBI_READ_FAULT) {
        assert(faulted);
        *(bp_rpc_fault_record_v1_t *)a2 = (bp_rpc_fault_record_v1_t){
            .cause = fault_cause, .pc = fault_pc, .tval = fault_pc,
        };
        fault_reads++;
        return (bp_rpc_sbi_ret_t){0, BP_RPC_CONTROL_OK};
    }
    assert(op == BP_RPC_SBI_REVOKE);
    if (faulted) {
        assert(fault_reads == 1);
    }
    installed_token = 0;
    faulted = false;
    revokes++;
    return (bp_rpc_sbi_ret_t){0, BP_RPC_CONTROL_OK};
}

static void fixture(void)
{
    bp_rpc_binding = (bp_rpc_binding_t){0};
    caller = server = sibling = idle = (tcb_t){0};
    caller_root = server_root = (pte_t){
        .valid = 1, .read = 1, .write = 1, .execute = 1, .user = 1,
    };
    test_roots[1] = &caller_root;
    test_roots[2] = &server_root;
    caller.root.cap = (cap_t){cap_page_table_cap, 1, 1, (word_t)&caller_root, 0};
    server.root.cap = (cap_t){cap_page_table_cap, 1, 2, (word_t)&server_root, 0};
    sibling.root = caller.root; /* same SATP, independently scheduled TCB */
    caller.tcbPriority = server.tcbPriority = 100;
    server.tcbState = (thread_state_t){ThreadState_BlockedOnReceive,
                                      (word_t)&endpoint};
    endpoint = (endpoint_t){EPState_Recv, {&server, &server}};
    server_cap.cap = (cap_t){.type = cap_thread_cap, .ptr = (word_t)&server};
    endpoint_cap = (cap_t){.type = cap_endpoint_cap,
                           .ptr = (word_t)&endpoint, .badge = 24090};
    current_extra_caps.excaprefs[0] = &server_cap;
    const word_t args[] = {0x10000, 0x20000, 0, 0, 0x404};
    memcpy(arguments, args, sizeof(args));
    ksCurThread = &caller;
    installed_token = 0;
    installs = queries = revokes = fault_reads = 0;
    faulted = false;
}

static void bind_ok(void)
{
    assert(bp_rpc_bind(BP_RPC_SEL4_BIND_ARGUMENTS, endpoint_cap, arguments)
           == EXCEPTION_NONE);
    assert(installed_token != 0 && installed_token == bp_rpc_binding.token);
}

static void expect_revoked(void)
{
    assert(installed_token == 0 && bp_rpc_binding.token == 0);
    assert(revokes == 1 && queries == 1);
    bp_rpc_kernel_exit();
    assert(revokes == 1); /* cleanup is idempotent, never a replay */
}

static void test_lease(void)
{
    fixture();
    bind_ok();
    bp_rpc_kernel_exit();
    bp_rpc_finalise_tcb(&sibling);
    assert(revokes == 0 && queries == 0);
    /* Returning to a sibling with the identical address space must revoke. */
    ksCurThread = &sibling;
    bp_rpc_kernel_exit();
    expect_revoked();
    ksCurThread = &caller;
    bp_rpc_kernel_exit();
    assert(installed_token == 0); /* scheduling back cannot revive authority */
    bind_ok();
    assert(installs == 2);
    bp_rpc_finalise_endpoint(&endpoint);
    assert(revokes == 2);

    fixture(); bind_ok(); ksCurThread = &idle;
    bp_rpc_kernel_exit(); expect_revoked();
    fixture(); bind_ok(); bp_rpc_finalise_tcb(&server); expect_revoked();
    fixture(); bind_ok(); bp_rpc_finalise_tcb(&caller); expect_revoked();

    fixture(); bind_ok();
    bp_rpc_cap_change(server_cap.cap); /* unrelated TCB capability */
    endpoint_t other = {0};
    cap_t other_cap = {.type = cap_endpoint_cap, .ptr = (word_t)&other};
    bp_rpc_cap_change(other_cap);
    assert(revokes == 0 && queries == 0);
    bp_rpc_cap_change(endpoint_cap);
    expect_revoked();
}

static void make_ineligible(unsigned kind)
{
    switch (kind) {
    case 0: server.tcbPriority--; break;
    case 1: server.tcbDomain++; break;
    case 2: server.tcbBoundNotification = &server; break;
    case 3: caller.tcbBoundNotification = &caller; break;
    case 4: server.tcbState.type = ThreadState_Inactive; break;
    case 5: endpoint.queue.end = &sibling; break;
    case 6: endpoint.state = EPState_Idle; break;
    case 7: server.tcbState.blocking = (word_t)&idle; break;
    default: abort();
    }
}

static void test_admission_and_policy_change(void)
{
    for (unsigned kind = 0; kind < 8; kind++) {
        fixture(); make_ineligible(kind);
        assert(bp_rpc_bind(BP_RPC_SEL4_BIND_ARGUMENTS, endpoint_cap, arguments)
               == EXCEPTION_SYSCALL_ERROR);
        assert(installs == 0 && revokes == 0);
        assert(current_syscall_error.type == seL4_IllegalOperation);
        fixture(); bind_ok(); make_ineligible(kind);
        bp_rpc_kernel_exit(); expect_revoked();
    }
}

static void test_fault_cleanup(void)
{
    const word_t pcs[] = {0, BIT(38), UINT64_C(0xffffffc000000000), UINT64_MAX};
    for (unsigned i = 0; i < sizeof(pcs) / sizeof(pcs[0]); i++) {
        fixture(); bind_ok();
        const word_t old_token = installed_token;
        fault_pc = pcs[i]; fault_cause = 12; faulted = true;
        /* A same-caller kernel return must retain fault quarantine until an
         * authorized cleanup path consumes the token-authenticated record. */
        bp_rpc_kernel_exit();
        assert(revokes == 0 && fault_reads == 0);
        assert(bp_rpc_decode_endpoint_invocation(BP_RPC_SEL4_UNBIND_LABEL,
                   0, endpoint_cap, true, arguments) == EXCEPTION_NONE);
        expect_revoked();
        assert(fault_reads == 1);
        bind_ok();
        assert(installed_token != old_token);
        bp_rpc_finalise_tcb(&server);
        assert(revokes == 2 && fault_reads == 1);
    }
}

static void test_thread_resume_binding(void)
{
    fixture();
    bind_ok();
    assert(installed_descriptor.version == BP_RPC_ABI_VERSION_V2);
    bp_rpc_finalise_tcb(&server);
    fixture();
    arguments[4] |= BP_RPC_SEL4_COUNTS_THREAD_RESUME;
    bind_ok();
    assert(bp_rpc_descriptor_v3_valid(&installed_descriptor));
    bp_rpc_kernel_exit();
    assert(revokes == 0);
    ksCurThread = &sibling;
    bp_rpc_kernel_exit();
    expect_revoked();
    fixture();
    arguments[4] |= UINT64_C(1) << 17;
    assert(bp_rpc_bind(BP_RPC_SEL4_BIND_ARGUMENTS, endpoint_cap, arguments)
           == EXCEPTION_SYSCALL_ERROR);
    assert(installs == 0 && current_syscall_error.type == seL4_InvalidArgument);
}

int main(void)
{
#if defined(CONFIG_KERNEL_MCS) || defined(ENABLE_SMP_SUPPORT)
    fixture();
    assert(bp_rpc_bind(BP_RPC_SEL4_BIND_ARGUMENTS, endpoint_cap, arguments)
           == EXCEPTION_SYSCALL_ERROR);
    assert(installs == 0 && current_syscall_error.type == seL4_IllegalOperation);
    /* Keep all scenarios referenced under the same -Werror build. */
    (void)test_lease;
    (void)test_admission_and_policy_change;
    (void)test_fault_cleanup;
    (void)test_thread_resume_binding;
#else
    test_lease();
    test_admission_and_policy_change();
    test_fault_cleanup();
    test_thread_resume_binding();
#endif
    puts("protected RPC kernel admission, scheduling lease, and cleanup: PASS");
    return 0;
}
