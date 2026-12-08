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
NANO_MODE ?= 2
NANO_WORKERS ?= 8
NANO_OPT ?= -O3
TARGET_BYPASS_TURNS ?= 128
LIFECYCLE_EPOCHS ?= 6
LIFECYCLE_EVICTION_LINES ?= 1024
LIFECYCLE_SV39 ?= 1
LIFECYCLE_ITERATIONS ?= 256
SIM_DEFINES ?=

ifeq ($(PREFETCH_FULL_LINE),1)
override SIM_DEFINES += BP_DCACHE_PREFETCH_FULL_LINE=1
else ifneq ($(PREFETCH_FULL_LINE),0)
$(error PREFETCH_FULL_LINE must be 0 or 1)
endif

CC     := $(ZP_INSTALL_DIR)/bin/riscv64-unknown-elf-gcc
CXX    := $(ZP_INSTALL_DIR)/bin/riscv64-unknown-elf-g++
NM     := $(ZP_INSTALL_DIR)/bin/riscv64-unknown-elf-nm
OPT_LEVEL ?= -O2
CFLAGS = $(OPT_LEVEL) \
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
RUN_LOG_FILTER := ps.cpp:|BSG-INFO:|BSG-PASS|BSG-FAIL|ALL TESTS PASSED|Benchmark|Mode:|MISS-TRACE|DIRTY-EVICTION|cycles:|Switches/context:|cycles/switch|Fatal:|%Error:|Aborting|CORE PASS|CORE FAIL|BSG PASS|BSG FAIL

SMOKE_TESTS := \
    mt_csr_isolation_test \
    mt_ctxtsw_smoke_test \
    mt_ctxtsw_logical_csr_readback_test \
    mt_frf_isolation_test \
    mt_regfile_test

CORRECTNESS_TESTS := \
    mt_machine_trap_test \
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
    mt_dependent_stream_benchmark \
    mt_nano_lookup_benchmark \
    mt_chain_probe_benchmark \
    mt_tenant_probe_benchmark \
    mt_coroutine_overhead_benchmark \
    mt_ddr_latency_benchmark \
    mt_prefetch_interleave_benchmark \
    mt_prefetch_nonresident_interleave_benchmark \
    mt_request_interleave_benchmark \
    mt_load_ahead_benchmark \
    mt_ctxtsw_nonresident_overhead_benchmark \
    mt_ctxtsw_store_handoff_benchmark

NONRESIDENT_TESTS := \
    mt_umode_nonresident_handoff_test \
    mt_umode_nonresident_sv39_handoff_test \
    mt_umode_nonresident_sv39_data_handoff_test

TESTS := $(SMOKE_TESTS) $(CORRECTNESS_TESTS) $(BENCHMARKS) $(NONRESIDENT_TESTS)
DEFAULT_TOPOLOGY_TESTS := $(filter-out mt_prefetch_nonresident_interleave_benchmark mt_dependent_stream_benchmark mt_nano_lookup_benchmark mt_chain_probe_benchmark mt_tenant_probe_benchmark mt_prefetch_handoff_lifecycle_test mt_umode_prefetch_handoff_lifecycle_test mt_prefetch_dirty_victim_test mt_prefetch_protocol_test,$(TESTS))

.PHONY: all clean build-sim rebuild-sim help check-harness FORCE $(addprefix run-, $(TESTS))

# Test programs are small. Recompile to prevent stale topology/flag combinations
# even when a user alternates A -> B -> A with the same output ELF name.
FORCE:

all: $(addprefix $(ZP_RISCV_DIR)/bp-tests/, $(addsuffix .riscv, $(DEFAULT_TOPOLOGY_TESTS)))
	@$(MAKE) $(ZP_RISCV_DIR)/bp-tests/mt_prefetch_nonresident_interleave_benchmark.riscv \
		$(ZP_RISCV_DIR)/bp-tests/mt_dependent_stream_benchmark.riscv \
		$(ZP_RISCV_DIR)/bp-tests/mt_nano_lookup_benchmark.riscv \
		$(ZP_RISCV_DIR)/bp-tests/mt_prefetch_handoff_lifecycle_test.riscv \
		$(ZP_RISCV_DIR)/bp-tests/mt_umode_prefetch_handoff_lifecycle_test.riscv \
		$(ZP_RISCV_DIR)/bp-tests/mt_prefetch_dirty_victim_test.riscv \
		$(ZP_RISCV_DIR)/bp-tests/mt_prefetch_protocol_test.riscv \
		NUM_THREADS=2 NUM_CONTEXTS=10

$(LOG_DIR):
	@mkdir -p $@

define TEST_RULES
$(ZP_RISCV_DIR)/bp-tests/$(1).riscv: $(TOP)/testing/$(1).c $(TOP)/testing/mt_seed.h FORCE | $(LOG_DIR)
	@echo "  [CC]    Compiling $(1).riscv (Threads: $(NUM_THREADS))..."
	@$$(CC) -o $$@ $$< $$(CFLAGS) >> $(LOG_DIR)/software_build.log 2>&1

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
	python3 $$(TOP)/testing/check_run.py $$(SIM_DIR)/run.log --test $(1) --exit-code $$$$sim_rc $$(if $$(RUN_EXPECT_DEPENDENT),--dependent-config=$$(RUN_EXPECT_DEPENDENT),) $$(if $$(RUN_EXPECT_NANO),--nano-mode=$$(RUN_EXPECT_NANO),) $$(if $$(RUN_EXPECT_NANO_WORKERS),--nano-workers=$$(RUN_EXPECT_NANO_WORKERS),)
endef

$(foreach t,$(TESTS),$(eval $(call TEST_RULES,$(t))))

$(ZP_RISCV_DIR)/bp-tests/mt_umode_nonresident_sv39_handoff_test.riscv: $(TOP)/testing/mt_umode_nonresident_handoff_test.c
$(ZP_RISCV_DIR)/bp-tests/mt_umode_nonresident_sv39_data_handoff_test.riscv: $(TOP)/testing/mt_umode_nonresident_handoff_test.c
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
$(ZP_RISCV_DIR)/bp-tests/mt_nano_lookup_benchmark.riscv: $(TOP)/software/include/bp_prefetch.h
$(ZP_RISCV_DIR)/bp-tests/mt_nano_lookup_benchmark.riscv: $(TOP)/testing/nano_lookup_data.h
$(ZP_RISCV_DIR)/bp-tests/mt_nano_lookup_benchmark.riscv: CC := $(CXX)
$(ZP_RISCV_DIR)/bp-tests/mt_nano_lookup_benchmark.riscv: OPT_LEVEL := $(NANO_OPT)
$(ZP_RISCV_DIR)/bp-tests/mt_nano_lookup_benchmark.riscv: CFLAGS += -std=gnu++20 -fno-exceptions -fno-rtti -fno-unwind-tables -fno-asynchronous-unwind-tables -nodefaultlibs -lgcc -Wl,--start-group -lc -lgloss_dramfs -Wl,--end-group -Wl,--start-group,--whole-archive -lperch -Wl,--no-whole-archive,--end-group -lgcc
$(ZP_RISCV_DIR)/bp-tests/mt_coroutine_overhead_benchmark.riscv: CC := $(CXX)
$(ZP_RISCV_DIR)/bp-tests/mt_coroutine_overhead_benchmark.riscv: OPT_LEVEL := $(NANO_OPT)
$(ZP_RISCV_DIR)/bp-tests/mt_coroutine_overhead_benchmark.riscv: CFLAGS += -std=gnu++20 -fno-exceptions -fno-rtti -fno-unwind-tables -fno-asynchronous-unwind-tables -nodefaultlibs -lgcc -Wl,--start-group -lc -lgloss_dramfs -Wl,--end-group -Wl,--start-group,--whole-archive -lperch -Wl,--no-whole-archive,--end-group -lgcc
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
run-mt_umode_nonresident_handoff_test: check-nonresident-config
run-mt_umode_resident_sv39_data_handoff_test: check-nonresident-config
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
TENANT_MODE ?= 0
TENANT_COUNT ?= 8
TENANT_PRE_ROUNDS ?= 0
$(ZP_RISCV_DIR)/bp-tests/mt_tenant_probe_benchmark.riscv: $(TOP)/software/include/bp_prefetch.h $(TOP)/testing/tenant_probe_data.h
$(ZP_RISCV_DIR)/bp-tests/mt_tenant_probe_benchmark.riscv: OPT_LEVEL := -O2
$(ZP_RISCV_DIR)/bp-tests/mt_tenant_probe_benchmark.riscv: CFLAGS += -Wl,--section-start=.tenantshared=0x80200000 -Wl,--section-start=.tenant0=0x80400000 -Wl,--section-start=.tenant1=0x80401040 -Wl,--section-start=.tenant2=0x80402080 -Wl,--section-start=.tenant3=0x804030c0 -Wl,--section-start=.tenant4=0x80404100 -Wl,--section-start=.tenant5=0x80405140 -Wl,--section-start=.tenant6=0x80406180 -Wl,--section-start=.tenant7=0x804071c0
run-mt_tenant_probe_benchmark: override SIM_DEFINES += BP_DCACHE_PREFETCH_ELS=$(PREFETCH_ELS) BP_PREFETCH_AXI_BYPASS
run-mt_tenant_probe_benchmark: RUN_INPUT := $(shell echo $$(( $(TENANT_MODE) | ($(TENANT_COUNT) << 8) | ($(TENANT_PRE_ROUNDS) << 16) )))
run-mt_tenant_probe_benchmark: RUN_INPUT_ADDR = $(shell $(NM) -n $(ZP_RISCV_DIR)/bp-tests/mt_tenant_probe_benchmark.riscv 2>/dev/null | awk '$$3 == "benchmark_config" { print "0x" $$1; exit }')
CHAIN_MODE ?= 2
CHAIN_WORKERS ?= 8
CHAIN_SET ?= 0
CHAIN_CFLAGS ?=
$(ZP_RISCV_DIR)/bp-tests/mt_chain_probe_benchmark.riscv: $(TOP)/software/include/bp_prefetch.h $(TOP)/testing/chain_probe_data.h
$(ZP_RISCV_DIR)/bp-tests/mt_chain_probe_benchmark.riscv: CC := $(CXX)
$(ZP_RISCV_DIR)/bp-tests/mt_chain_probe_benchmark.riscv: OPT_LEVEL := $(NANO_OPT)
$(ZP_RISCV_DIR)/bp-tests/mt_chain_probe_benchmark.riscv: CFLAGS += $(CHAIN_CFLAGS) -std=gnu++20 -fno-exceptions -fno-rtti -fno-unwind-tables -fno-asynchronous-unwind-tables -nodefaultlibs -lgcc -Wl,--start-group -lc -lgloss_dramfs -Wl,--end-group -Wl,--start-group,--whole-archive -lperch -Wl,--no-whole-archive,--end-group -lgcc
run-mt_chain_probe_benchmark: override SIM_DEFINES += BP_DCACHE_PREFETCH_ELS=$(PREFETCH_ELS) BP_PREFETCH_AXI_BYPASS
run-mt_chain_probe_benchmark: RUN_INPUT := $(shell echo $$(( $(CHAIN_MODE) | ($(CHAIN_WORKERS) << 8) | ($(CHAIN_SET) << 16) )))
run-mt_chain_probe_benchmark: RUN_INPUT_ADDR = $(shell $(NM) -n $(ZP_RISCV_DIR)/bp-tests/mt_chain_probe_benchmark.riscv 2>/dev/null | awk '$$3 == "benchmark_config" { print "0x" $$1; exit }')
run-mt_nano_lookup_benchmark: override SIM_DEFINES += BP_DCACHE_PREFETCH_ELS=$(PREFETCH_ELS) BP_PREFETCH_AXI_BYPASS
run-mt_nano_lookup_benchmark: RUN_INPUT := $(shell echo $$(( $(NANO_MODE) | ($(NANO_WORKERS) << 8) )))
run-mt_nano_lookup_benchmark: RUN_EXPECT_NANO := $(NANO_MODE)
run-mt_nano_lookup_benchmark: RUN_EXPECT_NANO_WORKERS := $(NANO_WORKERS)
run-mt_nano_lookup_benchmark: RUN_INPUT_ADDR = $(shell $(NM) -n $(ZP_RISCV_DIR)/bp-tests/mt_nano_lookup_benchmark.riscv 2>/dev/null | awk '$$3 == "benchmark_mode" { print "0x" $$1; exit }')
run-mt_nano_lookup_benchmark: check-nano-lookup-config
.PHONY: check-nano-lookup-config
check-nano-lookup-config:
	@if (( $(NUM_THREADS) != 2 || $(NUM_CONTEXTS) != 10 || $(PREFETCH_ELS) < 10 || $(PREFETCH_ELS) > 10 || $(NANO_MODE) < 0 || $(NANO_MODE) > 10 || $(NANO_WORKERS) < 2 || $(NANO_WORKERS) > 10 )); then \
		echo "ERROR: Nano lookup requires NUM_THREADS=2 NUM_CONTEXTS=10 PREFETCH_ELS=10, NANO_MODE in [0,10], and NANO_WORKERS in [2,10]"; exit 1; \
	fi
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
	@python3 -m unittest discover -s $(TOP)/testing -p test_check_run.py
