/* Kernel park/retarget and multi-client logic with the real adapter source;
 * only seL4 objects and SBI I/O are mocked. */
#define BP_RPC_KERNEL_TEST_HOOK
#define CONFIG_BLACKPARROT_RPC_RETARGET 1
#include "../platform/blackparrot/kernel/rpc.c"
#include <stdio.h>
#include <string.h>

tcb_t *ksCurThread;
__typeof__(current_syscall_error) current_syscall_error;
__typeof__(current_extra_caps) current_extra_caps;
pte_t *test_roots[4];

static tcb_t caller, client2, server, sibling, idle;
static endpoint_t endpoint;
static cte_t server_cap;
static pte_t caller_root, client2_root, server_root;
static cap_t endpoint_cap, endpoint_cap2;
static word_t arguments[10];
static word_t live_token, live_satp, live_badge, fault_pc;
static unsigned installs, retargets, queries, fault_reads, revokes;
static bool_t faulted;

bp_rpc_sbi_ret_t bp_rpc_test_sbi_call6(word_t op, word_t a0, word_t token,
                                       word_t a2, word_t a3, word_t a4)
{
    (void)a0;
    if (op == BP_RPC_SBI_INSTALL) {
        const bp_rpc_descriptor_v2_t *d = (void *)a0;
        assert(live_token == 0);
        assert(d->reserved0 == CONFIG_BLACKPARROT_RPC_BUDGET_UNITS);
        live_token = d->token;
        live_satp = d->caller_satp;
        live_badge = d->caller_badge;
        installs++;
        return (bp_rpc_sbi_ret_t){0, live_token};
    }
    assert(token == live_token && token != 0);
    if (op == BP_RPC_SBI_RETARGET) {
        if (faulted) {
            return (bp_rpc_sbi_ret_t){0, BP_RPC_CONTROL_FAULTED};
        }
        assert(a2 != 0 && a2 != live_token);
        live_token = a2;
        live_satp = a3;
        live_badge = a4;
        retargets++;
        return (bp_rpc_sbi_ret_t){0, BP_RPC_CONTROL_OK};
    }
    if (op == BP_RPC_SBI_QUERY) {
        queries++;
        return (bp_rpc_sbi_ret_t){0, faulted ? BP_RPC_CONTROL_FAULTED
                                            : BP_RPC_CONTROL_OK};
    }
    if (op == BP_RPC_SBI_READ_FAULT) {
        assert(faulted);
        *(bp_rpc_fault_record_v1_t *)a2 = (bp_rpc_fault_record_v1_t){
            .cause = 12, .pc = fault_pc, .tval = fault_pc,
        };
        fault_reads++;
        return (bp_rpc_sbi_ret_t){0, BP_RPC_CONTROL_OK};
    }
    assert(op == BP_RPC_SBI_REVOKE);
    live_token = 0;
    faulted = false;
    revokes++;
    return (bp_rpc_sbi_ret_t){0, BP_RPC_CONTROL_OK};
}

static void fixture(void)
{
    bp_rpc_binding = (bp_rpc_binding_t){0};
    for (int i = 0; i < BP_RPC_MAX_CLIENTS; i++) {
        bp_rpc_clients[i] = (bp_rpc_client_t){0};
    }
    bp_rpc_live = BP_RPC_PARKED;
    caller = client2 = server = sibling = idle = (tcb_t){0};
    caller_root = client2_root = server_root = (pte_t){
        .valid = 1, .read = 1, .write = 1, .execute = 1, .user = 1,
    };
    test_roots[1] = &caller_root;
    test_roots[2] = &server_root;
    test_roots[3] = &client2_root;
    caller.root.cap = (cap_t){cap_page_table_cap, 1, 1, (word_t)&caller_root, 0};
    server.root.cap = (cap_t){cap_page_table_cap, 1, 2, (word_t)&server_root, 0};
    client2.root.cap = (cap_t){cap_page_table_cap, 1, 3, (word_t)&client2_root, 0};
    sibling.root = caller.root;
    caller.tcbPriority = server.tcbPriority = client2.tcbPriority = 100;
    sibling.tcbPriority = 100;
    server.tcbState = (thread_state_t){ThreadState_BlockedOnReceive,
                                      (word_t)&endpoint};
    endpoint = (endpoint_t){EPState_Recv, {&server, &server}};
    server_cap.cap = (cap_t){.type = cap_thread_cap, .ptr = (word_t)&server};
    endpoint_cap = (cap_t){.type = cap_endpoint_cap,
                           .ptr = (word_t)&endpoint, .badge = 24090};
    endpoint_cap2 = endpoint_cap;
    endpoint_cap2.badge = 777;
    current_extra_caps.excaprefs[0] = &server_cap;
    const word_t args[] = {0x10000, 0x20000, 0, 0, 0x404};
    memcpy(arguments, args, sizeof(args));
    ksCurThread = &caller;
    live_token = 0;
    installs = retargets = queries = revokes = fault_reads = 0;
    faulted = false;
}

static word_t bind_as(tcb_t *thread, cap_t cap)
{
    ksCurThread = thread;
    assert(bp_rpc_bind(BP_RPC_SEL4_BIND_ARGUMENTS, cap, arguments)
           == EXCEPTION_NONE);
    return bp_rpc_clients[bp_rpc_client_of(thread)].token;
}

static void run(tcb_t *thread)
{
    ksCurThread = thread;
    bp_rpc_kernel_exit();
}

static void test_park_and_resume(void)
{
    fixture();
    const word_t token = bind_as(&caller, endpoint_cap);
    assert(installs == 1 && live_token == token && live_badge == 24090);
    run(&caller);
    assert(retargets == 0);
    /* A same-SATP sibling runs with the descriptor parked, not revoked. */
    run(&sibling);
    assert(retargets == 1 && revokes == 0 && live_token != token);
    assert(live_satp != bp_rpc_clients[0].satp && live_badge == 0);
    run(&idle);
    assert(retargets == 1); /* already parked */
    /* The caller resumes with its original token and identity. */
    run(&caller);
    assert(retargets == 2 && live_token == token && live_badge == 24090);
    assert(installs == 1);
}

static void test_two_clients(void)
{
    fixture();
    const word_t t1 = bind_as(&caller, endpoint_cap);
    const word_t t2 = bind_as(&client2, endpoint_cap2);
    assert(installs == 1 && t1 != t2);
    run(&client2);
    assert(live_token == t2 && live_badge == 777);
    run(&caller);
    assert(live_token == t1 && live_badge == 24090);
    /* Duplicate, unknown-server and wrong-endpoint binds are refused. */
    ksCurThread = &client2;
    assert(bp_rpc_bind(BP_RPC_SEL4_BIND_ARGUMENTS, endpoint_cap2, arguments)
           == EXCEPTION_SYSCALL_ERROR);
    /* Server ineligibility parks every client. */
    server.tcbPriority--;
    run(&caller);
    assert(live_token != t1 && live_token != t2 && revokes == 0);
    server.tcbPriority++;
    run(&caller);
    assert(live_token == t1);
    /* Unbinding the live client parks it; the other client keeps working. */
    assert(bp_rpc_decode_endpoint_invocation(BP_RPC_SEL4_UNBIND_LABEL, 0,
               endpoint_cap, true, arguments) == EXCEPTION_NONE);
    assert(revokes == 0 && live_token != t1);
    run(&caller);
    assert(live_token != t1);
    run(&client2);
    assert(live_token == t2);
    /* Destroying the last client tears the binding down. */
    bp_rpc_finalise_tcb(&client2);
    assert(revokes == 1 && bp_rpc_binding.token == 0);
}

static exception_t join_as(tcb_t *thread, cap_t cap)
{
    ksCurThread = thread;
    return bp_rpc_decode_endpoint_invocation(BP_RPC_SEL4_JOIN_LABEL, 0, cap, true, NULL);
}

static void test_endpoint_only_join(void)
{
    fixture();
    endpoint_cap2.mapped = TEST_EP_SEND | TEST_EP_GRANT_REPLY;
    current_extra_caps.excaprefs[0] = NULL;
    assert(join_as(&client2, endpoint_cap2) == EXCEPTION_SYSCALL_ERROR);
    current_extra_caps.excaprefs[0] = &server_cap;
    bind_as(&caller, endpoint_cap);
    current_extra_caps.excaprefs[0] = NULL;
    assert(join_as(&client2, endpoint_cap2) == EXCEPTION_SYSCALL_ERROR);
    assert(installs == 1 && retargets == 0);

    fixture();
    arguments[4] |= BP_RPC_SEL4_COUNTS_ALLOW_JOIN;
    const word_t owner_token = bind_as(&caller, endpoint_cap);
    assert(join_as(&client2, endpoint_cap2) == EXCEPTION_SYSCALL_ERROR);
    current_extra_caps.excaprefs[0] = NULL;
    for (unsigned rights = 0; rights <= TEST_EP_GRANT; rights++) {
        if (rights == (TEST_EP_SEND | TEST_EP_GRANT_REPLY)) {
            continue;
        }
        endpoint_cap2.mapped = rights;
        assert(join_as(&client2, endpoint_cap2) == EXCEPTION_SYSCALL_ERROR);
    }
    endpoint_cap2.mapped = TEST_EP_SEND | TEST_EP_GRANT_REPLY;
    cap_t wrong = endpoint_cap2;
    wrong.ptr = (word_t)&caller;
    assert(join_as(&client2, wrong) == EXCEPTION_SYSCALL_ERROR);
    assert(bp_rpc_decode_endpoint_invocation(BP_RPC_SEL4_JOIN_LABEL, 1,
            endpoint_cap2, true, arguments) == EXCEPTION_SYSCALL_ERROR);
    assert(bp_rpc_decode_endpoint_invocation(BP_RPC_SEL4_JOIN_LABEL, 0,
            endpoint_cap2, false, NULL) == EXCEPTION_SYSCALL_ERROR);
    assert(join_as(&client2, endpoint_cap2) == EXCEPTION_NONE);
    const word_t second_token = bp_rpc_clients[bp_rpc_client_of(&client2)].token;
    assert(second_token != owner_token);
    assert(join_as(&client2, endpoint_cap2) == EXCEPTION_SYSCALL_ERROR);
    run(&client2);
    assert(live_badge == 777 && live_token == second_token && installs == 1);
    run(&caller);
    assert(live_badge == 24090 && live_token == owner_token);
    /* Grant is also sufficient for an ordinary Call with Send. */
    run(&client2);
    assert(bp_rpc_decode_endpoint_invocation(BP_RPC_SEL4_UNBIND_LABEL, 0,
           endpoint_cap2, true, NULL) == EXCEPTION_NONE);
    endpoint_cap2.mapped = TEST_EP_SEND | TEST_EP_GRANT;
    assert(join_as(&client2, endpoint_cap2) == EXCEPTION_NONE);
    assert(bp_rpc_clients[bp_rpc_client_of(&client2)].token != second_token);
    run(&client2);
    assert(live_badge == 777);
    bp_rpc_finalise_tcb(&caller);
    assert(live_token == 0 && revokes == 1);
    assert(join_as(&client2, endpoint_cap2) == EXCEPTION_SYSCALL_ERROR);

    fixture();
    arguments[4] |= BP_RPC_SEL4_COUNTS_ALLOW_JOIN | BP_RPC_SEL4_COUNTS_THREAD_RESUME;
    assert(bp_rpc_bind(BP_RPC_SEL4_BIND_ARGUMENTS, endpoint_cap, arguments)
           == EXCEPTION_SYSCALL_ERROR);
    arguments[4] &= ~BP_RPC_SEL4_COUNTS_THREAD_RESUME;
    assert(bp_rpc_bind(BP_RPC_SEL4_BIND_REGION_ARGUMENTS, endpoint_cap, arguments)
           == EXCEPTION_SYSCALL_ERROR);
    assert(installs == 0);
}

static void test_compatible_binding_modes(void)
{
    fixture();
    bind_as(&caller, endpoint_cap);
    ksCurThread = &client2;
    for (unsigned i = 0; i < BP_RPC_SEL4_BIND_ARGUMENTS; i++) {
        arguments[i] ^= 1;
        assert(bp_rpc_bind(BP_RPC_SEL4_BIND_ARGUMENTS, endpoint_cap2, arguments)
               == EXCEPTION_SYSCALL_ERROR);
        arguments[i] ^= 1;
    }
    bp_rpc_binding.region_token = 1;
    assert(bp_rpc_bind(BP_RPC_SEL4_BIND_ARGUMENTS, endpoint_cap2, arguments)
           == EXCEPTION_SYSCALL_ERROR);
    assert(installs == 1 && retargets == 0);

    fixture();
    arguments[4] |= BP_RPC_SEL4_COUNTS_THREAD_RESUME;
    bind_as(&caller, endpoint_cap);
    ksCurThread = &client2;
    assert(bp_rpc_bind(BP_RPC_SEL4_BIND_ARGUMENTS, endpoint_cap2, arguments)
           == EXCEPTION_SYSCALL_ERROR);
    run(&caller);
    assert(live_token != 0 && revokes == 0);
    run(&sibling);
    assert(live_token == 0 && revokes == 1 && retargets == 0);
}

static void test_faulted_retarget(void)
{
    fixture();
    bind_as(&caller, endpoint_cap);
    fault_pc = 0x1234;
    faulted = true;
    run(&sibling); /* RETARGET reports FAULTED: full revoke with fault read */
    assert(revokes == 1 && fault_reads == 1 && bp_rpc_binding.token == 0);
    run(&caller);
    assert(revokes == 1);
}

static void test_server_teardown(void)
{
    fixture();
    bind_as(&caller, endpoint_cap);
    bind_as(&client2, endpoint_cap2);
    bp_rpc_finalise_tcb(&server);
    assert(revokes == 1 && bp_rpc_binding.token == 0);
    assert(bp_rpc_client_of(&caller) == BP_RPC_PARKED);
}

int main(void)
{
    test_park_and_resume();
    test_two_clients();
    test_endpoint_only_join();
    test_compatible_binding_modes();
    test_faulted_retarget();
    test_server_teardown();
    puts("protected RPC kernel park/retarget and multiple clients: PASS");
    return 0;
}
