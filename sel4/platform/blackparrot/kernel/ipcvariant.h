/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Baseline-validation variants for ordinary seL4 IPC on BlackParrot.
 *
 * These options exist to make the ordinary-IPC comparison fair. They never
 * change the protected-RPC contract:
 *   BLACKPARROT_IPC_COUNTERS   count fastpath/slowpath IPC and VSpace switches
 *   BLACKPARROT_STOCK_IPC      omit protected-RPC hooks from the IPC paths
 *   BLACKPARROT_UP_LOCAL_FENCE skip SBI remote fences with an empty hart mask
 *   BLACKPARROT_ASID_REUSE     keep TLB entries across VSpace switches by
 *                              assigning each live VSpace a hardware ASID slot
 */

#pragma once

#include <config.h>
#include <types.h>

#ifdef CONFIG_BLACKPARROT_IPC_COUNTERS
enum {
    BP_IPC_FAST_CALL = 0,
    BP_IPC_FAST_REPLY_RECV,
    BP_IPC_SLOW_CALL,
    BP_IPC_SLOW_REPLY_RECV,
    BP_IPC_SLOW_OTHER,
    BP_IPC_VSPACE_SWITCH,
    BP_IPC_HW_ASID_FLUSH,
    BP_IPC_COUNTERS
};
extern word_t bp_ipc_counters[BP_IPC_COUNTERS];
#define BP_IPC_COUNT(index) (bp_ipc_counters[(index)]++)
#else
#define BP_IPC_COUNT(index) do { } while (0)
#endif

/* Unknown-syscall number that returns the counters in a0..a6. Passing a0=1
 * clears them after the read. */
#define BP_IPC_COUNTER_SYSCALL ((word_t)-77)

/* BlackParrot's implemented satp ASID width (asid_width = 1). The TLB tags
 * entries with only these bits, and a protected hardware call switches SATP
 * without a TLB flush, so caller and server must differ in them. */
#define BP_HW_ASID_BITS 1
#define BP_HW_ASID_MASK ((1u << BP_HW_ASID_BITS) - 1u)

void bp_ipc_counters_report(void);
word_t bp_hw_asid_slot_of(asid_t asid);
bool_t bp_hw_asid_pin(asid_t asid, word_t slot);
void bp_hw_asid_unpin_all(void);
void bp_set_vspace_root(paddr_t addr, asid_t asid);
void bp_hw_asid_release(asid_t asid);
