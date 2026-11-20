# Native and RV64 share unmodified libraries, adapters, fixtures and operations.
PRPC_LIBRARY ?= json
PRPC_LIB_DIR := $(TOP)/testing/.prpc-libraries/$(PRPC_LIBRARY)
PRPC_LIB_CC := $(ZP_INSTALL_DIR)/bin/riscv64-unknown-elf-gcc
PRPC_LIB_OBJCOPY := $(ZP_INSTALL_DIR)/bin/riscv64-unknown-elf-objcopy
PRPC_LIB_NM := $(ZP_INSTALL_DIR)/bin/riscv64-unknown-elf-nm
PRPC_LIB_NAMES := json lz4 blake2 zlib
ifeq ($(filter $(PRPC_LIBRARY),$(PRPC_LIB_NAMES)),)
$(error PRPC_LIBRARY must be json, lz4, blake2 or zlib)
endif
PRPC_LIB_ID_json := 0
PRPC_LIB_ID_lz4 := 1
PRPC_LIB_ID_blake2 := 2
PRPC_LIB_ID_zlib := 3
PRPC_VENDOR_lz4 := $(TOP)/software/vendor/lz4/lz4.c
PRPC_FLAGS_lz4 := -DLZ4_FREESTANDING=1 -DLZ4_memcpy=memcpy -DLZ4_memmove=memmove -DLZ4_memset=memset -include string.h
PRPC_VENDOR_blake2 := $(TOP)/software/vendor/blake2/blake2s-ref.c
PRPC_VENDOR_zlib := $(addprefix $(TOP)/software/vendor/zlib/,inflate.c inftrees.c inffast.c zutil.c adler32.c)
PRPC_FLAGS_zlib := -DZ_SOLO -DNO_GZIP -DHAVE_MEMCPY -include string.h
PRPC_LIB_FLAGS := -O2 -std=c11 -Wall -ffunction-sections -fdata-sections -ffreestanding -fno-builtin -msmall-data-limit=0 -mcmodel=medany -DPRPC_LARGE_IMAGES -DPRPC_BENCH_LIBRARY_ID=$(PRPC_LIB_ID_$(PRPC_LIBRARY)) -I$(TOP)/software/include -I$(TOP)/testing -nostartfiles -nostdlib $(PRPC_FLAGS_$(PRPC_LIBRARY))
PRPC_LIB_COMMON := $(TOP)/software/runtime/prpc.c $(TOP)/software/runtime/prpc_blackparrot.c $(TOP)/software/examples/libraries/$(PRPC_LIBRARY)_plugin.c $(PRPC_VENDOR_$(PRPC_LIBRARY))
PRPC_LIB_VENDOR_DIR := $(if $(filter json,$(PRPC_LIBRARY)),jsmn,$(PRPC_LIBRARY))
PRPC_LIB_DEPS := $(wildcard $(TOP)/software/include/prpc*.h $(TOP)/software/runtime/prpc_internal.h $(TOP)/software/vendor/$(PRPC_LIB_VENDOR_DIR)/*.h) $(TOP)/testing/prpc_layout.h $(TOP)/testing/prpc_target.ld
$(PRPC_LIB_DIR):
	mkdir -p $@
$(PRPC_LIB_DIR)/entry.o: $(TOP)/software/runtime/prpc_blackparrot_entry.S | $(PRPC_LIB_DIR)
	$(PRPC_LIB_CC) -c $< -o $@
$(PRPC_LIB_DIR)/server.elf: FORCE $(PRPC_LIB_COMMON) $(PRPC_LIB_DEPS) $(PRPC_LIB_DIR)/entry.o $(TOP)/testing/prpc_target_server.c | $(PRPC_LIB_DIR)
	$(PRPC_LIB_CC) $(PRPC_LIB_FLAGS) -DPRPC_BLACKPARROT_EXTERNAL_BINDING -Wl,--gc-sections -Wl,--defsym,IMAGE_LIMIT=0x80000 -Wl,--defsym,IMAGE_BASE=0x90000 -Wl,-T,$(TOP)/testing/prpc_target.ld $(PRPC_LIB_COMMON) $(PRPC_LIB_DIR)/entry.o $(TOP)/testing/prpc_target_server.c -lc -lgcc -o $@
$(PRPC_LIB_DIR)/client.elf: FORCE $(PRPC_LIB_COMMON) $(PRPC_LIB_DEPS) $(TOP)/testing/prpc_target_libraries.c $(TOP)/testing/prpc_benchmark_report.h $(TOP)/software/tests/library_workloads.c $(TOP)/software/tests/library_workloads.h $(TOP)/software/tests/library_fixtures.c | $(PRPC_LIB_DIR)
	$(PRPC_LIB_CC) $(PRPC_LIB_FLAGS) -Wl,--gc-sections -Wl,--defsym,IMAGE_LIMIT=0x80000 -Wl,--defsym,IMAGE_BASE=0x10000 -Wl,-T,$(TOP)/testing/prpc_target.ld $(PRPC_LIB_COMMON) $(TOP)/software/tests/library_workloads.c $(TOP)/software/tests/library_fixtures.c $(TOP)/testing/prpc_target_libraries.c -lc -lgcc -o $@
$(PRPC_LIB_DIR)/%.bin: $(PRPC_LIB_DIR)/%.elf
	$(PRPC_LIB_OBJCOPY) -O binary $< $@
$(PRPC_LIB_DIR)/prpc_target_metadata.h: $(PRPC_LIB_DIR)/server.bin $(PRPC_LIB_DIR)/client.bin $(TOP)/testing/prpc_image_metadata.py
	python3 $(TOP)/testing/prpc_image_metadata.py $(PRPC_LIB_DIR) $(PRPC_LIB_NM)
$(PRPC_LIB_DIR)/images.S: $(PRPC_LIB_DIR)/prpc_target_metadata.h
	@test -f $@ || python3 $(TOP)/testing/prpc_image_metadata.py $(PRPC_LIB_DIR) $(PRPC_LIB_NM)
TEST_EXTRA_SOURCES_mt_protected_library_workloads_test = $(PRPC_LIB_DIR)/images.S
$(ZP_RISCV_DIR)/bp-tests/mt_protected_library_workloads_test.riscv: $(PRPC_LIB_DIR)/prpc_target_metadata.h $(PRPC_LIB_DIR)/images.S $(TOP)/testing/mt_protected_library_runtime_test.c $(TOP)/testing/prpc_layout.h $(TOP)/software/tests/library_fixture_names.h $(TOP)/testing/prpc_benchmark_report.h
$(ZP_RISCV_DIR)/bp-tests/mt_protected_library_workloads_test.riscv: CFLAGS += -I$(PRPC_LIB_DIR)
run-mt_protected_library_workloads_test: check-rpc-config
