# Build independently linked U-mode images for the common C runtime gate.
PRPC_TARGET_BYTES ?= 64
PRPC_IMAGE_DIR := $(TOP)/testing/.prpc-target
PRPC_IMAGE_CC := $(ZP_INSTALL_DIR)/bin/riscv64-unknown-elf-gcc
PRPC_IMAGE_OBJCOPY := $(ZP_INSTALL_DIR)/bin/riscv64-unknown-elf-objcopy
PRPC_IMAGE_NM := $(ZP_INSTALL_DIR)/bin/riscv64-unknown-elf-nm
PRPC_IMAGE_FLAGS := -O2 -std=c11 -Wall -Wextra -Werror -ffreestanding -fno-builtin -msmall-data-limit=0 -mcmodel=medany -DPRPC_TARGET -DPRPC_TARGET_BYTES=$(PRPC_TARGET_BYTES) -I$(TOP)/software/include -nostartfiles -nostdlib
PRPC_IMAGE_COMMON := $(TOP)/software/runtime/prpc.c $(TOP)/software/runtime/prpc_blackparrot.c $(TOP)/software/examples/text_plugin.c
PRPC_IMAGE_HEADERS := $(TOP)/software/include/prpc.h $(TOP)/software/include/prpc_blackparrot.h
$(PRPC_IMAGE_DIR):
	mkdir -p $@
$(PRPC_IMAGE_DIR)/server.elf: $(PRPC_IMAGE_COMMON) $(PRPC_IMAGE_HEADERS) $(TOP)/software/runtime/prpc_blackparrot_entry.S $(TOP)/testing/prpc_target_server.c $(TOP)/testing/prpc_target.ld | $(PRPC_IMAGE_DIR)
	$(PRPC_IMAGE_CC) $(PRPC_IMAGE_FLAGS) -DPRPC_BLACKPARROT_EXTERNAL_BINDING -Wl,--defsym,IMAGE_LIMIT=0x10000 -Wl,--defsym,IMAGE_BASE=0x20000 -Wl,-T,$(TOP)/testing/prpc_target.ld $(PRPC_IMAGE_COMMON) $(TOP)/software/runtime/prpc_blackparrot_entry.S $(TOP)/testing/prpc_target_server.c -lc -lgcc -o $@
$(PRPC_IMAGE_DIR)/client.elf: FORCE $(PRPC_IMAGE_COMMON) $(PRPC_IMAGE_HEADERS) $(TOP)/testing/prpc_target_client.c $(TOP)/testing/prpc_target.ld | $(PRPC_IMAGE_DIR)
	$(PRPC_IMAGE_CC) $(PRPC_IMAGE_FLAGS) -Wl,--defsym,IMAGE_LIMIT=0x10000 -Wl,--defsym,IMAGE_BASE=0x10000 -Wl,-T,$(TOP)/testing/prpc_target.ld $(PRPC_IMAGE_COMMON) $(TOP)/testing/prpc_target_client.c -lc -lgcc -o $@
$(PRPC_IMAGE_DIR)/%.bin: $(PRPC_IMAGE_DIR)/%.elf
	$(PRPC_IMAGE_OBJCOPY) -O binary $< $@
$(PRPC_IMAGE_DIR)/prpc_target_metadata.h: $(PRPC_IMAGE_DIR)/server.bin $(PRPC_IMAGE_DIR)/client.bin $(TOP)/testing/prpc_image_metadata.py
	python3 $(TOP)/testing/prpc_image_metadata.py $(PRPC_IMAGE_DIR) $(PRPC_IMAGE_NM)
$(PRPC_IMAGE_DIR)/images.S: $(PRPC_IMAGE_DIR)/prpc_target_metadata.h
	@test -f $@ || python3 $(TOP)/testing/prpc_image_metadata.py $(PRPC_IMAGE_DIR) $(PRPC_IMAGE_NM)
TEST_EXTRA_SOURCES_mt_protected_library_runtime_test = $(PRPC_IMAGE_DIR)/images.S
$(ZP_RISCV_DIR)/bp-tests/mt_protected_library_runtime_test.riscv: $(PRPC_IMAGE_DIR)/prpc_target_metadata.h $(PRPC_IMAGE_DIR)/images.S
$(ZP_RISCV_DIR)/bp-tests/mt_protected_library_runtime_test.riscv: CFLAGS += -I$(PRPC_IMAGE_DIR)
run-mt_protected_library_runtime_test: check-rpc-config
