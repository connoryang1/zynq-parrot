# SPDX-License-Identifier: GPL-2.0-only

declare_platform(blackparrot KernelPlatformBlackParrot PLAT_BLACKPARROT KernelArchRiscV)

if(KernelPlatformBlackParrot)
    declare_seL4_arch(riscv64)
    config_option(
        KernelBlackParrotTestFinish BLACKPARROT_TEST_FINISH
        "Allow the focused seL4test driver to proxy DebugHalt to SBI shutdown"
        DEFAULT OFF
    )
    config_option(
        KernelBlackParrotIpcCounters BLACKPARROT_IPC_COUNTERS
        "Count fastpath/slowpath IPC and VSpace switches; read with syscall -77"
        DEFAULT OFF
    )
    config_option(
        KernelBlackParrotStockIpc BLACKPARROT_STOCK_IPC
        "Omit protected-RPC hooks from IPC paths (stock-seL4 IPC baseline)"
        DEFAULT OFF
    )
    config_option(
        KernelBlackParrotUpLocalFence BLACKPARROT_UP_LOCAL_FENCE
        "Uniprocessor: skip SBI remote fences whose hart mask is empty"
        DEFAULT OFF
    )
    config_string(
        KernelBlackParrotRpcBudgetUnits BLACKPARROT_RPC_BUDGET_UNITS
        "Protected-call hardware budget in 256-cycle units (0 = unbounded; needs budget RTL)"
        DEFAULT 0
        UNQUOTE
    )
    config_option(
        KernelBlackParrotRpcRetarget BLACKPARROT_RPC_RETARGET
        "Park/retarget the protected-RPC descriptor instead of revoking; multiple clients (needs RETARGET RTL)"
        DEFAULT OFF
    )
    config_option(
        KernelBlackParrotAsidReuse BLACKPARROT_ASID_REUSE
        "Keep TLB entries across VSpace switches using hardware ASID slots"
        DEFAULT OFF
    )
    config_set(KernelRiscVPlatform RISCV_PLAT "blackparrot")
    config_set(KernelPlatformFirstHartID FIRST_HART_ID 0)
    config_set(KernelOpenSBIPlatform OPENSBI_PLATFORM "generic")
    list(APPEND KernelDTSList "tools/dts/blackparrot.dts")
    list(APPEND KernelDTSList "src/plat/blackparrot/overlay-blackparrot.dts")
    declare_default_headers(
        TIMER_FREQUENCY 8000000
        MAX_IRQ 0
        INTERRUPT_CONTROLLER drivers/irq/riscv_plic_dummy.h
    )
else()
    unset(KernelPlatformFirstHartID CACHE)
endif()

add_sources(
    DEP "KernelPlatformBlackParrot"
    CFILES src/plat/blackparrot/machine/rpc.c
           src/plat/blackparrot/machine/ipcvariant.c
)
