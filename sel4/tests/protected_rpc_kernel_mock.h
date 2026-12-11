/* Minimal seL4 boundary model for executing the real kernel adapter on host. */
#pragma once

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include "blackparrot_rpc_abi.h"

typedef uint64_t word_t;
typedef unsigned asid_t;
typedef bool bool_t;
typedef int exception_t;
enum { EXCEPTION_NONE, EXCEPTION_SYSCALL_ERROR };
enum { seL4_NoError, seL4_IllegalOperation, seL4_TruncatedMessage,
       seL4_InvalidCapability, seL4_DeleteFirst, seL4_InvalidArgument,
       seL4_FailedLookup };
enum { cap_page_table_cap, cap_thread_cap, cap_endpoint_cap };
enum { EPState_Recv, EPState_Idle };
enum { ThreadState_Running, ThreadState_BlockedOnReceive,
       ThreadState_Inactive, ThreadState_Restart };
enum { tcbVTable, badgeRegister, msgInfoRegister, seL4_PageBits = 12,
       wordBits = 64, SATP_MODE = 8, asidInvalid = 0 };
#define BIT(n) (UINT64_C(1) << (n))
#define IS_ALIGNED(v, n) (((v) & (BIT(n) - 1)) == 0)
#define ASID_HIGH(a) ((a) >> 9)
#define EP_PTR(v) ((endpoint_t *)(v))
#define TCB_PTR(v) ((tcb_t *)(v))
#define PTE_PTR(v) ((pte_t *)(v))
#define TCB_PTR_CTE_PTR(t, s) (&(t)->root)
#define NODE_STATE(s) (s)
#define userError(...) ((void)0)
#define fail(message) abort()

typedef struct pte {
    word_t valid, read, write, execute, user, ppn;
} pte_t;
typedef struct cap {
    word_t type, mapped, asid, ptr, badge;
} cap_t;
typedef struct cte { cap_t cap; } cte_t;
typedef struct thread_state { word_t type, blocking; } thread_state_t;
typedef struct tcb {
    cte_t root;
    thread_state_t tcbState;
    word_t tcbPriority, tcbDomain;
    void *tcbBoundNotification;
    word_t registers[3];
    word_t ipc_buffer[16];
} tcb_t;
typedef struct tcb_queue { tcb_t *head, *end; } tcb_queue_t;
typedef struct endpoint { word_t state; tcb_queue_t queue; } endpoint_t;
typedef struct { word_t words[1]; } satp_t;
typedef struct { word_t label, length; } seL4_MessageInfo_t;
typedef struct { exception_t status; pte_t *vspace_root; } findVSpaceForASID_ret_t;
typedef struct { pte_t *ptSlot; word_t ptBitsLeft; } lookupPTSlot_ret_t;

extern tcb_t *ksCurThread;
extern struct { word_t type, invalidCapNumber, invalidArgumentNumber; }
    current_syscall_error;
extern struct { cte_t *excaprefs[1]; } current_extra_caps;
extern pte_t *test_roots[4];

#define GETTER(name, type, field) \
    static inline word_t name(type value) { return value.field; }
GETTER(cap_get_capType, cap_t, type)
GETTER(cap_page_table_cap_get_capPTIsMapped, cap_t, mapped)
GETTER(cap_page_table_cap_get_capPTMappedASID, cap_t, asid)
GETTER(cap_page_table_cap_get_capPTBasePtr, cap_t, ptr)
GETTER(cap_thread_cap_get_capTCBPtr, cap_t, ptr)
GETTER(cap_endpoint_cap_get_capEPPtr, cap_t, ptr)
GETTER(cap_endpoint_cap_get_capEPBadge, cap_t, badge)
/* For endpoint caps only, the mock's mapped word stores IPC rights. */
enum { TEST_EP_SEND = 1, TEST_EP_GRANT_REPLY = 2, TEST_EP_GRANT = 4 };
static inline bool_t cap_endpoint_cap_get_capCanSend(cap_t cap) { return cap.mapped & TEST_EP_SEND; }
static inline bool_t cap_endpoint_cap_get_capCanGrant(cap_t cap) { return cap.mapped & TEST_EP_GRANT; }
static inline bool_t cap_endpoint_cap_get_capCanGrantReply(cap_t cap) { return cap.mapped & TEST_EP_GRANT_REPLY; }
GETTER(thread_state_get_tsType, thread_state_t, type)
GETTER(thread_state_get_blockingObject, thread_state_t, blocking)
#undef GETTER
#define PTE_GETTER(field) \
    static inline word_t pte_ptr_get_##field(pte_t *p) { return p->field; }
PTE_GETTER(valid)
PTE_GETTER(read)
PTE_GETTER(write)
PTE_GETTER(execute)
PTE_GETTER(user)
PTE_GETTER(ppn)
#undef PTE_GETTER

static inline tcb_queue_t ep_ptr_get_queue(endpoint_t *e) { return e->queue; }
static inline word_t endpoint_ptr_get_state(endpoint_t *e) { return e->state; }
static inline word_t addrFromPPtr(void *p) { return (word_t)p; }
static inline satp_t satp_new(word_t mode, asid_t asid, word_t ppn)
{
    return (satp_t){{mode << 60 | (word_t)asid << 44 | ppn}};
}
static inline findVSpaceForASID_ret_t findVSpaceForASID(asid_t asid)
{
    return (findVSpaceForASID_ret_t){EXCEPTION_NONE, test_roots[asid]};
}
static inline lookupPTSlot_ret_t lookupPTSlot(pte_t *root, word_t address)
{
    (void)address;
    return (lookupPTSlot_ret_t){root, seL4_PageBits};
}
static inline word_t *lookupIPCBuffer(bool_t receive, tcb_t *t)
{
    (void)receive;
    return t->ipc_buffer;
}
static inline void setRegister(tcb_t *t, word_t reg, word_t value)
{
    t->registers[reg] = value;
}
static inline unsigned setMR(tcb_t *t, word_t *buffer, word_t n, word_t value)
{
    (void)t;
    buffer[n] = value;
    return n + 1;
}
static inline seL4_MessageInfo_t seL4_MessageInfo_new(word_t label,
    word_t caps, word_t extra, word_t length)
{
    (void)caps;
    (void)extra;
    return (seL4_MessageInfo_t){label, length};
}
static inline word_t wordFromMessageInfo(seL4_MessageInfo_t info)
{
    return info.label << 7 | info.length;
}
static inline void setThreadState(tcb_t *t, word_t state)
{
    t->tcbState.type = state;
}
static inline word_t getSyscallArg(word_t n, word_t *buffer) { return buffer[n]; }

/* Supplied by the real platform header in the kernel build. */
void bp_rpc_finalise_tcb(tcb_t *tcb);
void bp_rpc_kernel_exit(void);
