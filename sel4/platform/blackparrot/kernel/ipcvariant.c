/* SPDX-License-Identifier: GPL-2.0-only */

#include <config.h>
#include <types.h>
#include <api/types.h>
#include <arch/machine.h>
#include <arch/machine/registerset.h>
#include <model/statedata.h>
#include <object/structures.h>
#include <plat/machine/ipcvariant.h>

#ifdef CONFIG_BLACKPARROT_IPC_COUNTERS
word_t bp_ipc_counters[BP_IPC_COUNTERS];
#endif

void bp_ipc_counters_report(void)
{
#ifdef CONFIG_BLACKPARROT_IPC_COUNTERS
    tcb_t *thread = NODE_STATE(ksCurThread);
    const bool_t clear = getRegister(thread, a0) == 1;
    static const register_t out[BP_IPC_COUNTERS] = { a0, a1, a2, a3, a4, a5, a6 };
    for (int i = 0; i < BP_IPC_COUNTERS; i++) {
        setRegister(thread, out[i], bp_ipc_counters[i]);
        if (clear) {
            bp_ipc_counters[i] = 0;
        }
    }
#endif
}

#ifdef CONFIG_BLACKPARROT_ASID_REUSE
/* BlackParrot tags TLB entries with a one-bit ASID (asid_width = 1). seL4
 * ASIDs are 16 bits, so map each live seL4 ASID onto one of the hardware
 * slots and flush only when a slot changes owner. Every other seL4 TLB
 * maintenance operation stays a full local sfence.vma (see machine.h), so
 * this changes only the per-switch flush, never invalidation after a mapping
 * change. */
#define BP_HW_ASID_SLOTS (1u << BP_HW_ASID_BITS)
static asid_t bp_hw_asid_owner[BP_HW_ASID_SLOTS];
static bool_t bp_hw_asid_valid[BP_HW_ASID_SLOTS];
static bool_t bp_hw_asid_pinned[BP_HW_ASID_SLOTS];
static word_t bp_hw_asid_victim;
/* Set while a VSpace runs under a borrowed (pinned, foreign) hardware ASID.
 * Its TLB entries alias the slot owner's, so they are flushed on exit. */
static bool_t bp_hw_asid_borrowed;

static void bp_full_flush(void)
{
    asm volatile("fence w, rw" ::: "memory");
    asm volatile("sfence.vma" ::: "memory");
}

word_t bp_hw_asid_slot_of(asid_t asid)
{
    for (word_t i = 0; i < BP_HW_ASID_SLOTS; i++) {
        if (bp_hw_asid_valid[i] && bp_hw_asid_owner[i] == asid) {
            return i;
        }
    }
    return BP_HW_ASID_SLOTS;
}

void bp_set_vspace_root(paddr_t addr, asid_t asid)
{
    BP_IPC_COUNT(BP_IPC_VSPACE_SWITCH);
    satp_t satp;
    if (asid == 0) {
        /* The kernel-only root (idle thread or an invalid VSpace). Rare;
         * keep the original conservative behaviour. */
        satp = satp_new(SATP_MODE, 0, addr >> seL4_PageBits);
        write_satp(satp.words[0]);
        bp_full_flush();
        bp_hw_asid_borrowed = true;
        return;
    }
    word_t slot = bp_hw_asid_slot_of(asid);
    bool_t flush = bp_hw_asid_borrowed;
    bp_hw_asid_borrowed = false;
    if (slot == BP_HW_ASID_SLOTS) {
        /* Take an unpinned slot if there is one; otherwise borrow slot 0 and
         * flush around this VSpace's tenure. */
        for (word_t tries = 0; tries < BP_HW_ASID_SLOTS; tries++) {
            word_t candidate = bp_hw_asid_victim;
            bp_hw_asid_victim = (bp_hw_asid_victim + 1) % BP_HW_ASID_SLOTS;
            if (!bp_hw_asid_pinned[candidate]) {
                slot = candidate;
                break;
            }
        }
        if (slot == BP_HW_ASID_SLOTS) {
            slot = 0;
            bp_hw_asid_borrowed = true;
            flush = true;
        } else {
            bp_hw_asid_owner[slot] = asid;
            bp_hw_asid_valid[slot] = true;
            BP_IPC_COUNT(BP_IPC_HW_ASID_FLUSH);
            satp = satp_new(SATP_MODE, slot, addr >> seL4_PageBits);
            write_satp(satp.words[0]);
            asm volatile("fence w, rw" ::: "memory");
            /* Full flush: an ASID-specific sfence is not relied upon. */
            asm volatile("sfence.vma" ::: "memory");
            if (flush) {
                bp_full_flush();
            }
            return;
        }
    }
    satp = satp_new(SATP_MODE, slot, addr >> seL4_PageBits);
    write_satp(satp.words[0]);
    if (flush) {
        BP_IPC_COUNT(BP_IPC_HW_ASID_FLUSH);
        bp_full_flush();
    }
}

bool_t bp_hw_asid_pin(asid_t asid, word_t slot)
{
    if (slot >= BP_HW_ASID_SLOTS || bp_hw_asid_pinned[slot]) {
        return false;
    }
    /* Move the ASID to the requested slot; the slot's previous owner (and
     * any old slot of this ASID) lose their TLB entries. */
    for (word_t i = 0; i < BP_HW_ASID_SLOTS; i++) {
        if (bp_hw_asid_valid[i] && bp_hw_asid_owner[i] == asid && i != slot) {
            bp_hw_asid_valid[i] = false;
        }
    }
    bp_hw_asid_owner[slot] = asid;
    bp_hw_asid_valid[slot] = true;
    bp_hw_asid_pinned[slot] = true;
    bp_full_flush();
    return true;
}

void bp_hw_asid_unpin_all(void)
{
    for (word_t i = 0; i < BP_HW_ASID_SLOTS; i++) {
        bp_hw_asid_pinned[i] = false;
    }
}

void bp_hw_asid_release(asid_t asid)
{
    for (word_t i = 0; i < BP_HW_ASID_SLOTS; i++) {
        if (bp_hw_asid_valid[i] && bp_hw_asid_owner[i] == asid) {
            bp_hw_asid_valid[i] = false;
            bp_hw_asid_pinned[i] = false;
        }
    }
    bp_full_flush();
}
#else
void bp_set_vspace_root(paddr_t addr, asid_t asid)
{
    (void)addr;
    (void)asid;
}

void bp_hw_asid_release(asid_t asid)
{
    (void)asid;
}
#endif
