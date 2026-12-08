# Makefile.env declares clean first; never make bare invocation destructive.
.DEFAULT_GOAL := help
TOP ?= $(shell git rev-parse --show-toplevel)
include $(TOP)/Makefile.env

# Ensure LOG_DIR is a solid absolute path
LOG_DIR := $(shell pwd)/logs

# Preserve the simulator's exit status when concise run output is filtered.
SHELL := /bin/bash
.SHELLFLAGS := -o pipefail -c

# Default to the accepted static FPGA topology, including SRAM eviction.
NUM_THREADS ?= 2
NUM_CONTEXTS ?= 4
BENCH_MODE ?= 2
DIAGNOSTIC ?= 0
BARRIER ?= 0
PREFETCH_ELS ?= 10
PREFETCH_FULL_LINE ?= 0
PROTOCOL_CASE ?= 1
DDR_LATENCY_VERBOSE ?= 1
STREAMS ?= 4
STREAM_NODES ?= 32
TARGET_BYPASS_TURNS ?= 128
LIFECYCLE_EPOCHS ?= 6
LIFECYCLE_EVICTION_LINES ?= 1024
LIFECYCLE_SV39 ?= 1
LIFECYCLE_ITERATIONS ?= 256
RPC_FLUSH_ON_SWITCH ?= 0
THREAD_RESUME_SAMPLES ?= 7
NETWORK_SAMPLES ?= 2
SIM_DEFINES ?=

ifeq ($(PREFETCH_FULL_LINE),1)
override SIM_DEFINES += BP_DCACHE_PREFETCH_FULL_LINE=1
else ifneq ($(PREFETCH_FULL_LINE),0)
$(error PREFETCH_FULL_LINE must be 0 or 1)
endif

CC     := $(ZP_INSTALL_DIR)/bin/riscv64-unknown-elf-gcc
NM     := $(ZP_INSTALL_DIR)/bin/riscv64-unknown-elf-nm
CFLAGS = -O2 \
          -I$(TOP)/software/include \
          -I$(ZP_INSTALL_DIR)/riscv64-unknown-elf/include \
          --specs=$(ZP_INSTALL_DIR)/riscv64-unknown-elf/lib/dramfs.specs \
          --specs=$(ZP_INSTALL_DIR)/riscv64-unknown-elf/lib/perch.specs \
          -DNUM_THREADS=$(NUM_THREADS) \
          -DBP_NUM_THREADS=$(NUM_THREADS) \
          -DBP_NUM_CONTEXTS=$(NUM_CONTEXTS) \
          -DBENCH_DIAGNOSTIC=$(DIAGNOSTIC) \
          -DBENCH_BARRIER=$(BARRIER)

SIM_DIR := $(TOP)/cosim/black-parrot-minimal-example/verilator
RUN_LOG_FILTER := ps.cpp:|BSG-INFO:|BSG-PASS|BSG-FAIL|ALL TESTS PASSED|Benchmark|Mode:|Prefix|Resume cycles:|MISS-TRACE|DIRTY-EVICTION|cycles:|Switches/context:|cycles/switch|Fatal:|%Error:|Aborting|CORE PASS|CORE FAIL|BSG PASS|BSG FAIL

SMOKE_TESTS := \
    mt_csr_isolation_test \
    mt_ctxtsw_smoke_test \
    mt_ctxtsw_logical_csr_readback_test \
    mt_frf_isolation_test \
    mt_regfile_test

CORRECTNESS_TESTS := \
    mt_machine_trap_test \
    mt_protected_rpc_reference_test \
    mt_protected_rpc_control_test \
    mt_protected_rpc_sbi_prepare_test \
    mt_protected_rpc_hardware_test \
    mt_protected_rpc_v2_hardware_test \
    mt_protected_rpc_retarget_test \
    mt_protected_rpc_alias_test \
    mt_satp_asid_itlb_tag_test \
    mt_protected_rpc_budget_recovery_test \
    mt_protected_rpc_thread_resume_test \
    mt_protected_rpc_thread_resume_instruction_fault_test \
    mt_protected_rpc_thread_resume_benchmark \
    mt_protected_rpc_network_benchmark \
    mt_protected_rpc_fault_recovery_test \
    mt_protected_rpc_load_fault_recovery_test \
    mt_protected_rpc_store_fault_recovery_test \
    mt_protected_rpc_instruction_fault_recovery_test \
    mt_protected_rpc_library_test \
    mt_opensbi_csr_probe_test \
    mt_satp_asid_warl_test \
    mt_cache_miss_trace_test \
    mt_remote_seed_order_test \
    mt_resident_reseed_fetch_test \
    mt_context_csr_rebind_test \
    mt_resident_relaunch_register_test \
    mt_resident_relaunch_prefetch_test \
    mt_resident_reseed_irq_test \
    mt_umode_prefetch_test \
    mt_prefetch_hint_test \
    mt_prefetch_queue_depth_test \
    mt_prefetch_handoff_lifecycle_test \
    mt_umode_prefetch_handoff_lifecycle_test \
    mt_dirty_eviction_integrity_test \
    mt_prefetch_dirty_victim_test \
    mt_prefetch_protocol_test \
    mt_icache_replay_test \
    mt_umode_resident_sv39_data_handoff_test \
    mt_ctxtsw_register_target_test \
    mt_ctxtsw_target_bypass_stress_test \
    mt_abi_preservation_test \
    mt_ctxtsw_gpr_ring_stress \
    mt_ctxtsw_late_wb_hazard_test \
    mt_nonresident_independent_late_result_test \
    mt_ctxtsw_load_overlap_test \
    mt_ctxtsw_pure_ring_stress_test

BENCHMARKS := \
    mt_rpc_context_transport_benchmark \
    mt_dependent_stream_benchmark \
    mt_ddr_latency_benchmark \
    mt_prefetch_interleave_benchmark \
    mt_prefetch_nonresident_interleave_benchmark \
    mt_request_interleave_benchmark \
    mt_load_ahead_benchmark \
    mt_ctxtsw_nonresident_overhead_benchmark \
    mt_context_resume_prefix_benchmark \
    mt_ctxtsw_store_handoff_benchmark

NONRESIDENT_TESTS := \
    mt_umode_nonresident_handoff_test \
    mt_umode_nonresident_sv39_handoff_test \
    mt_umode_nonresident_sv39_data_handoff_test

TESTS := $(SMOKE_TESTS) $(CORRECTNESS_TESTS) $(BENCHMARKS) $(NONRESIDENT_TESTS)
DEFAULT_TOPOLOGY_TESTS := $(filter-out mt_prefetch_nonresident_interleave_benchmark mt_dependent_stream_benchmark mt_prefetch_handoff_lifecycle_test mt_umode_prefetch_handoff_lifecycle_test mt_prefetch_dirty_victim_test mt_prefetch_protocol_test,$(TESTS))

.PHONY: all clean build-sim rebuild-sim help check-harness FORCE $(addprefix run-, $(TESTS))

# Test programs are small. Recompile to prevent stale topology/flag combinations
# even when a user alternates A -> B -> A with the same output ELF name.
FORCE:

all: $(addprefix $(ZP_RISCV_DIR)/bp-tests/, $(addsuffix .riscv, $(DEFAULT_TOPOLOGY_TESTS)))
	@$(MAKE) $(ZP_RISCV_DIR)/bp-tests/mt_prefetch_nonresident_interleave_benchmark.riscv \
		$(ZP_RISCV_DIR)/bp-tests/mt_dependent_stream_benchmark.riscv \
		$(ZP_RISCV_DIR)/bp-tests/mt_prefetch_handoff_lifecycle_test.riscv \
		$(ZP_RISCV_DIR)/bp-tests/mt_umode_prefetch_handoff_lifecycle_test.riscv \
		$(ZP_RISCV_DIR)/bp-tests/mt_prefetch_dirty_victim_test.riscv \
		$(ZP_RISCV_DIR)/bp-tests/mt_prefetch_protocol_test.riscv \
		NUM_THREADS=2 NUM_CONTEXTS=10

$(LOG_DIR):
	@mkdir -p $@

TEST_EXTRA_SOURCES_mt_protected_rpc_library_test := $(TOP)/testing/protected_rpc_demo_service.S
TEST_EXTRA_SOURCES_mt_protected_rpc_thread_resume_benchmark := \
    $(TOP)/sel4/src/protected_rpc.c \
    $(TOP)/sel4/src/protected_rpc_hardware_blackparrot.c \
    $(TOP)/sel4/src/protected_rpc_blackparrot_server.c \
    $(TOP)/sel4/src/protected_rpc_sel4.c

LWIP_NETWORK_ROOT := $(TOP)/sel4/workloads/vendor/lwip/src
LWIP_NETWORK_PORT := $(TOP)/sel4/workloads/lwip_udp
LWIP_NETWORK_SOURCES := $(addprefix $(LWIP_NETWORK_ROOT)/,core/def.c core/inet_chksum.c core/init.c core/ip.c core/mem.c core/memp.c core/netif.c core/pbuf.c core/udp.c core/ipv4/ip4.c core/ipv4/ip4_addr.c)
TEST_EXTRA_SOURCES_mt_protected_rpc_network_benchmark := $(TEST_EXTRA_SOURCES_mt_protected_rpc_thread_resume_benchmark) $(TOP)/sel4/sel4test/sel4_rpc_network_service.c $(LWIP_NETWORK_PORT)/workload.c $(LWIP_NETWORK_SOURCES)

define TEST_RULES
$(ZP_RISCV_DIR)/bp-tests/$(1).riscv: $(TOP)/testing/$(1).c $(TOP)/testing/mt_seed.h FORCE | $(LOG_DIR)
	@echo "  [CC]    Compiling $(1).riscv (Threads: $(NUM_THREADS))..."
	@$$(CC) -o $$@ $$< $$(TEST_EXTRA_SOURCES_$(1)) $$(CFLAGS) >> $(LOG_DIR)/software_build.log 2>&1

run-$(1): $(ZP_RISCV_DIR)/bp-tests/$(1).riscv
	@echo "  [CLEAN] Refreshing $(1) environment..."
	@rm -f $$(SIM_DIR)/prog.riscv $$(SIM_DIR)/prog.mem $$(SIM_DIR)/prog.nbf $$(SIM_DIR)/run.log
	@$$(MAKE) -C $$(SIM_DIR) build NUM_THREADS=$$(NUM_THREADS) NUM_CONTEXTS=$$(NUM_CONTEXTS) EXTRA_DEFINES="$$(SIM_DEFINES)" $$(if $$(TRACE),TRACE=$$(TRACE),) > $(LOG_DIR)/verilator_build.log 2>&1 || \
		{ echo "ERROR: model build failed; no previous runtime result is valid"; exit 1; }
	@echo "  [RUN]   Executing $(1) in simulator..."
	@set +e; \
	$$(MAKE) -C $$(SIM_DIR) run PROG=$(1) NUM_THREADS=$$(NUM_THREADS) NUM_CONTEXTS=$$(NUM_CONTEXTS) EXTRA_DEFINES="$$(SIM_DEFINES)" $$(if $$(TRACE),TRACE=$$(TRACE),) $$(if $$(RUN_INPUT),RUN_INPUT="$$(RUN_INPUT)" RUN_INPUT_ADDR="$$(RUN_INPUT_ADDR)",) | grep -E "$$(RUN_LOG_FILTER)"; \
	sim_rc=$$$${PIPESTATUS[0]}; \
	set -e; \
	python3 $$(TOP)/testing/check_run.py $$(SIM_DIR)/run.log --test $(1) --exit-code $$$$sim_rc $$(if $$(RUN_EXPECT_DEPENDENT),--dependent-config=$$(RUN_EXPECT_DEPENDENT),)
endef

$(foreach t,$(TESTS),$(eval $(call TEST_RULES,$(t))))

$(ZP_RISCV_DIR)/bp-tests/mt_umode_nonresident_sv39_handoff_test.riscv: $(TOP)/testing/mt_umode_nonresident_handoff_test.c
$(ZP_RISCV_DIR)/bp-tests/mt_umode_nonresident_sv39_data_handoff_test.riscv: $(TOP)/testing/mt_umode_nonresident_handoff_test.c
$(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_reference_test.riscv: CFLAGS += -DRPC_FLUSH_ON_SWITCH=$(RPC_FLUSH_ON_SWITCH)
$(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_library_test.riscv: $(TOP)/software/include/bp_protected_rpc.h $(TOP)/testing/protected_rpc_demo_service.S
$(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_network_benchmark.riscv: CFLAGS += -ffunction-sections -fdata-sections -Wl,--gc-sections -I$(TOP)/sel4/include -I$(TOP)/sel4/internal -I$(TOP)/sel4/tests/mock_sel4 -I$(TOP)/sel4/sel4test -I$(LWIP_NETWORK_PORT) -I$(LWIP_NETWORK_ROOT)/include -DCONFIG_PLAT_BLACKPARROT=1 -DBP_NETWORK_FREESTANDING=1 -DBP_NETWORK_SAMPLES=$(NETWORK_SAMPLES)
$(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_network_benchmark.riscv: $(TEST_EXTRA_SOURCES_mt_protected_rpc_network_benchmark) $(TOP)/sel4/sel4test/sel4_rpc_network_service.h $(LWIP_NETWORK_PORT)/workload.h $(LWIP_NETWORK_PORT)/lwipopts.h $(LWIP_NETWORK_PORT)/arch/cc.h
$(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_thread_resume_test.riscv: $(TOP)/sel4/internal/blackparrot_rpc_abi.h
$(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_thread_resume_instruction_fault_test.riscv: $(TOP)/testing/mt_protected_rpc_thread_resume_test.c $(TOP)/sel4/internal/blackparrot_rpc_abi.h
$(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_thread_resume_benchmark.riscv: CFLAGS += -ffunction-sections -fdata-sections -fno-builtin-memchr -Wl,--gc-sections -I$(TOP)/sel4/include -I$(TOP)/sel4/internal -I$(TOP)/sel4/tests/mock_sel4 -DBP_THREAD_RESUME_SAMPLES=$(THREAD_RESUME_SAMPLES)
$(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_thread_resume_benchmark.riscv: $(TEST_EXTRA_SOURCES_mt_protected_rpc_thread_resume_benchmark) $(TOP)/sel4/internal/blackparrot_rpc_abi.h $(TOP)/sel4/internal/protected_rpc_blackparrot.h
$(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_control_test.riscv $(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_sbi_prepare_test.riscv $(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_hardware_test.riscv $(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_v2_hardware_test.riscv $(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_retarget_test.riscv $(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_alias_test.riscv $(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_budget_recovery_test.riscv $(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_fault_recovery_test.riscv $(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_load_fault_recovery_test.riscv $(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_store_fault_recovery_test.riscv $(ZP_RISCV_DIR)/bp-tests/mt_protected_rpc_instruction_fault_recovery_test.riscv: $(TOP)/sel4/internal/blackparrot_rpc_abi.h
$(ZP_RISCV_DIR)/bp-tests/mt_ctxtsw_load_overlap_test.riscv $(ZP_RISCV_DIR)/bp-tests/mt_load_ahead_benchmark.riscv: $(TOP)/software/include/bp_load_ahead.h
$(ZP_RISCV_DIR)/bp-tests/mt_request_interleave_benchmark.riscv: $(TOP)/software/include/bp_load_ahead.h
$(ZP_RISCV_DIR)/bp-tests/mt_ctxtsw_target_bypass_stress_test.riscv: CFLAGS += -DCTXTSW_TARGET_BYPASS_TURNS=$(TARGET_BYPASS_TURNS)
$(ZP_RISCV_DIR)/bp-tests/mt_resident_relaunch_prefetch_test.riscv: $(TOP)/testing/mt_resident_relaunch_register_test.c $(TOP)/software/include/bp_prefetch.h
$(ZP_RISCV_DIR)/bp-tests/mt_prefetch_interleave_benchmark.riscv: $(TOP)/testing/mt_request_interleave_benchmark.c $(TOP)/software/include/bp_prefetch.h
$(ZP_RISCV_DIR)/bp-tests/mt_prefetch_nonresident_interleave_benchmark.riscv: $(TOP)/software/include/bp_prefetch.h
$(ZP_RISCV_DIR)/bp-tests/mt_prefetch_hint_test.riscv: $(TOP)/software/include/bp_prefetch.h
$(ZP_RISCV_DIR)/bp-tests/mt_prefetch_dirty_victim_test.riscv $(ZP_RISCV_DIR)/bp-tests/mt_prefetch_protocol_test.riscv: $(TOP)/software/include/bp_prefetch.h
$(ZP_RISCV_DIR)/bp-tests/mt_ddr_latency_benchmark.riscv: $(TOP)/software/include/bp_prefetch.h
$(ZP_RISCV_DIR)/bp-tests/mt_ddr_latency_benchmark.riscv: CFLAGS += -DDDR_LATENCY_VERBOSE=$(DDR_LATENCY_VERBOSE)
$(ZP_RISCV_DIR)/bp-tests/mt_dependent_stream_benchmark.riscv: $(TOP)/software/include/bp_prefetch.h
$(ZP_RISCV_DIR)/bp-tests/mt_dependent_stream_benchmark.riscv: $(TOP)/testing/dependent_stream_data.h
$(ZP_RISCV_DIR)/bp-tests/mt_prefetch_queue_depth_test.riscv: $(TOP)/software/include/bp_prefetch.h
$(ZP_RISCV_DIR)/bp-tests/mt_prefetch_handoff_lifecycle_test.riscv: $(TOP)/software/include/bp_prefetch.h
$(ZP_RISCV_DIR)/bp-tests/mt_umode_prefetch_handoff_lifecycle_test.riscv: $(TOP)/software/include/bp_prefetch.h
$(ZP_RISCV_DIR)/bp-tests/mt_umode_prefetch_handoff_lifecycle_test.riscv: CFLAGS += -DBP_LIFECYCLE_EPOCHS=$(LIFECYCLE_EPOCHS) -DBP_LIFECYCLE_EVICTION_LINES=$(LIFECYCLE_EVICTION_LINES) -DBP_LIFECYCLE_SV39=$(LIFECYCLE_SV39) -DBP_LIFECYCLE_ITERATIONS=$(LIFECYCLE_ITERATIONS)
$(ZP_RISCV_DIR)/bp-tests/mt_umode_prefetch_test.riscv: $(TOP)/software/include/bp_prefetch.h

.PHONY: check-nonresident-config
check-nonresident-config:
	@if (( $(NUM_THREADS) != 2 || $(NUM_CONTEXTS) != 4 )); then \
		echo "ERROR: maintained nonresident gates require NUM_THREADS=2 NUM_CONTEXTS=4"; \
		exit 1; \
	fi

.PHONY: check-ten-logical-config
check-ten-logical-config:
	@if (( $(NUM_THREADS) != 2 || $(NUM_CONTEXTS) != 10 )); then \
		echo "ERROR: ten-logical-context benchmarks requires NUM_THREADS=2 NUM_CONTEXTS=10"; exit 1; \
	fi
	@if (( $(PREFETCH_ELS) < 1 || $(PREFETCH_ELS) > 10 )); then \
		echo "ERROR: ten-logical-context benchmarks PREFETCH_ELS must be in [1,10]"; exit 1; \
	fi
	@if (( $(BENCH_MODE) < 0 || $(BENCH_MODE) > 3 )); then \
		echo "ERROR: ten-logical-context benchmarks BENCH_MODE must be in [0,3]"; exit 1; \
	fi

.PHONY: check-rpc-config
check-rpc-config:
	@if (( $(NUM_THREADS) != 2 || ($(NUM_CONTEXTS) != 4 && $(NUM_CONTEXTS) != 10) )); then \
		echo "ERROR: RPC tests require NUM_THREADS=2 and NUM_CONTEXTS=4 or 10"; \
		exit 1; \
	fi
run-mt_umode_nonresident_handoff_test: check-nonresident-config
run-mt_umode_resident_sv39_data_handoff_test: check-nonresident-config
run-mt_rpc_context_transport_benchmark: check-rpc-config
run-mt_protected_rpc_hardware_test: check-rpc-config
run-mt_protected_rpc_sbi_prepare_test: check-rpc-config
run-mt_protected_rpc_v2_hardware_test: check-rpc-config
run-mt_protected_rpc_retarget_test: check-rpc-config
run-mt_protected_rpc_alias_test: check-rpc-config
run-mt_protected_rpc_budget_recovery_test: check-rpc-config
run-mt_protected_rpc_thread_resume_test: check-rpc-config
run-mt_protected_rpc_thread_resume_instruction_fault_test: check-rpc-config
run-mt_protected_rpc_thread_resume_benchmark: check-rpc-config
run-mt_protected_rpc_network_benchmark: check-rpc-config
run-mt_protected_rpc_fault_recovery_test: check-rpc-config
run-mt_protected_rpc_load_fault_recovery_test: check-rpc-config
run-mt_protected_rpc_store_fault_recovery_test: check-rpc-config
run-mt_protected_rpc_instruction_fault_recovery_test: check-rpc-config
run-mt_resident_reseed_fetch_test: check-nonresident-config
run-mt_context_csr_rebind_test: check-nonresident-config
run-mt_resident_relaunch_register_test: check-nonresident-config
run-mt_resident_relaunch_prefetch_test: check-nonresident-config
run-mt_resident_relaunch_prefetch_test: override SIM_DEFINES += BP_DCACHE_PREFETCH_ELS=$(PREFETCH_ELS) BP_PREFETCH_AXI_BYPASS
run-mt_resident_reseed_irq_test: check-nonresident-config
run-mt_remote_seed_order_test: check-nonresident-config
run-mt_ctxtsw_target_bypass_stress_test: check-nonresident-config
run-mt_nonresident_independent_late_result_test: check-nonresident-config
run-mt_ctxtsw_load_overlap_test: check-nonresident-config
run-mt_load_ahead_benchmark: check-nonresident-config
run-mt_request_interleave_benchmark: check-nonresident-config
run-mt_prefetch_interleave_benchmark: check-nonresident-config
run-mt_prefetch_nonresident_interleave_benchmark: override SIM_DEFINES += BP_DCACHE_PREFETCH_ELS=$(PREFETCH_ELS) BP_PREFETCH_AXI_BYPASS
run-mt_prefetch_handoff_lifecycle_test: override SIM_DEFINES += BP_DCACHE_PREFETCH_ELS=$(PREFETCH_ELS) BP_PREFETCH_AXI_BYPASS
run-mt_umode_prefetch_handoff_lifecycle_test: override SIM_DEFINES += BP_DCACHE_PREFETCH_ELS=$(PREFETCH_ELS) BP_PREFETCH_AXI_BYPASS
run-mt_ddr_latency_benchmark: override SIM_DEFINES += BP_DCACHE_PREFETCH_ELS=$(PREFETCH_ELS) BP_PREFETCH_AXI_BYPASS
run-mt_dependent_stream_benchmark: override SIM_DEFINES += BP_DCACHE_PREFETCH_ELS=$(PREFETCH_ELS) BP_PREFETCH_AXI_BYPASS
run-mt_dependent_stream_benchmark: RUN_INPUT = $(shell echo $$(( $(BENCH_MODE) | ($(STREAMS) << 8) | ($(STREAM_NODES) << 16) )))
run-mt_dependent_stream_benchmark: RUN_EXPECT_DEPENDENT = $(RUN_INPUT)
run-mt_dependent_stream_benchmark: RUN_INPUT_ADDR = $(shell $(NM) -n $(ZP_RISCV_DIR)/bp-tests/mt_dependent_stream_benchmark.riscv 2>/dev/null | awk '$$3 == "benchmark_config" { print "0x" $$1; exit }')
run-mt_dependent_stream_benchmark: check-dependent-topology check-dependent-config
.PHONY: check-dependent-topology
check-dependent-topology:
	@if (( $(NUM_THREADS) < 2 || $(NUM_THREADS) > 4 || $(NUM_CONTEXTS) != 10 || $(PREFETCH_ELS) < 1 || $(PREFETCH_ELS) > 10 )); then \
		echo "ERROR: dependent streams require NUM_THREADS in [2,4], NUM_CONTEXTS=10, and PREFETCH_ELS in [1,10]"; exit 1; \
	fi
	@if (( $(BENCH_MODE) < 0 || $(BENCH_MODE) > 3 )); then \
		echo "ERROR: dependent streams BENCH_MODE must be in [0,3]"; exit 1; \
	fi
.PHONY: check-dependent-config
check-dependent-config:
	@if (( ($(STREAMS) != 2 && $(STREAMS) != 3 && $(STREAMS) != 4 && $(STREAMS) != 10) || $(STREAM_NODES) < $(STREAMS) || $(STREAM_NODES) > 1280 || $(STREAM_NODES) % $(STREAMS) != 0 || $(PREFETCH_ELS) < $(STREAMS) )); then \
		echo "ERROR: dependent streams require STREAMS=2, 3, 4 or 10, divisible STREAM_NODES in [STREAMS,1280], and PREFETCH_ELS >= STREAMS"; exit 1; \
	fi
run-mt_prefetch_nonresident_interleave_benchmark: RUN_INPUT := $(BENCH_MODE)
run-mt_prefetch_nonresident_interleave_benchmark: RUN_INPUT_ADDR = $(shell $(NM) -n $(ZP_RISCV_DIR)/bp-tests/mt_prefetch_nonresident_interleave_benchmark.riscv 2>/dev/null | awk '$$3 == "benchmark_mode" { print "0x" $$1; exit }')
run-mt_prefetch_nonresident_interleave_benchmark: check-ten-logical-config

# Directed victim/progress regressions use the qualified two-bank/ten-context
# detached-prefetch configuration. Their critical sections use one context.
.PHONY: check-prefetch-victim-config check-prefetch-protocol-config
check-prefetch-victim-config:
	@if (( $(NUM_THREADS) != 2 || $(NUM_CONTEXTS) != 10 || $(PREFETCH_ELS) < 1 || $(PREFETCH_ELS) > 10 )); then \
		echo "ERROR: prefetch victim gates require NUM_THREADS=2 NUM_CONTEXTS=10 PREFETCH_ELS in [1,10]"; exit 1; \
	fi
check-prefetch-protocol-config: check-prefetch-victim-config
	@if (( $(PROTOCOL_CASE) < 1 || $(PROTOCOL_CASE) > 3 || $(PREFETCH_ELS) < 2 )); then \
		echo "ERROR: prefetch protocol gate requires PROTOCOL_CASE in [1,3] and PREFETCH_ELS >= 2"; exit 1; \
	fi
run-mt_prefetch_dirty_victim_test run-mt_prefetch_protocol_test: override SIM_DEFINES += BP_DCACHE_PREFETCH_ELS=$(PREFETCH_ELS) BP_PREFETCH_AXI_BYPASS
run-mt_prefetch_handoff_lifecycle_test: check-ten-logical-config
run-mt_umode_prefetch_handoff_lifecycle_test: check-ten-logical-config
run-mt_prefetch_dirty_victim_test: check-prefetch-victim-config
run-mt_prefetch_protocol_test: check-prefetch-protocol-config
run-mt_prefetch_protocol_test: RUN_INPUT = $(PROTOCOL_CASE)
run-mt_prefetch_protocol_test: RUN_INPUT_ADDR = $(shell $(NM) -n $(ZP_RISCV_DIR)/bp-tests/mt_prefetch_protocol_test.riscv 2>/dev/null | awk '$$3 == "protocol_case" { print "0x" $$1; exit }')
run-mt_umode_nonresident_sv39_handoff_test: check-nonresident-config
run-mt_umode_nonresident_sv39_data_handoff_test: check-nonresident-config
run-mt_ctxtsw_nonresident_overhead_benchmark: check-nonresident-config
run-mt_context_resume_prefix_benchmark: check-nonresident-config check-context-resume-config
run-mt_context_resume_prefix_benchmark: RUN_INPUT = $(BENCH_MODE)
run-mt_context_resume_prefix_benchmark: RUN_INPUT_ADDR = $(shell $(NM) -n $(ZP_RISCV_DIR)/bp-tests/mt_context_resume_prefix_benchmark.riscv 2>/dev/null | awk '$$3 == "benchmark_mode" { print "0x" $$1; exit }')

.PHONY: check-context-resume-config
check-context-resume-config:
	@if (( $(BENCH_MODE) < 0 || $(BENCH_MODE) > 3 )); then \
		echo "ERROR: context-resume BENCH_MODE must be in [0,3]"; exit 1; \
	fi

clean::
	@echo "  [RM] Cleaning build artifacts..."
	@$(RM) $(addprefix $(ZP_RISCV_DIR)/bp-tests/, $(addsuffix .riscv, $(TESTS)))
	@$(RM) -rf $(LOG_DIR)

build-sim: | $(LOG_DIR)
	@echo "  [MODEL] Building Verilator model (Threads: $(NUM_THREADS))..."
	@$(MAKE) -C $(SIM_DIR) build NUM_THREADS=$(NUM_THREADS) NUM_CONTEXTS=$(NUM_CONTEXTS) $(if $(TRACE),TRACE=$(TRACE),) > $(LOG_DIR)/verilator_build.log 2>&1 || \
		(echo "ERROR: Verilator build failed. Check $(LOG_DIR)/verilator_build.log"; exit 1)
	@echo "  [SUCCESS] Model ready."

rebuild-sim:
	@echo "  [CLEAN] Removing old Verilator objects (obj_dir)..."
	@rm -rf $(SIM_DIR)/obj_dir $(SIM_DIR)/bsg_blackparrot_pkg.sv
	@$(MAKE) build-sim

help:
	@echo "Targets:"
	@echo "  make all                compile all tests"
	@echo "  make run-<test>         compile and run one test"
	@echo "  make build-sim          build hardware model"
	@echo "  make rebuild-sim        clean hardware and rebuild"
	@echo "  make check-harness      run host-side verdict unit tests"
	@echo ""
	@echo "Smoke tests:"
	@$(foreach t,$(SMOKE_TESTS),echo "  $(t)";)
	@echo ""
	@echo "Correctness tests:"
	@$(foreach t,$(CORRECTNESS_TESTS),echo "  $(t)";)
	@echo ""
	@echo "Benchmarks:"
	@$(foreach t,$(BENCHMARKS),echo "  $(t)";)
	@echo ""
	@echo "Nonresident tests (run with NUM_THREADS=2 NUM_CONTEXTS=4):"
	@$(foreach t,$(NONRESIDENT_TESTS),echo "  $(t)";)

check-harness:
	@python3 -m unittest discover -s $(TOP)/testing -p 'test_*.py'
