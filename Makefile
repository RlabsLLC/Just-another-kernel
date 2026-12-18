CC ?= cc
KERNEL_LD ?= i686-elf-ld
ZIG ?= tools/zig/zig

HOST_OS := $(shell uname -s)

ifeq ($(HOST_OS),Darwin)
TARGET_FLAGS := -target i686-elf -m32
else
TARGET_FLAGS := -m32
endif

ifeq ($(shell if command -v $(KERNEL_LD) >/dev/null 2>&1; then echo 0; else echo 1; fi),1)
ifeq ($(shell if command -v x86_64-elf-ld >/dev/null 2>&1; then echo 0; else echo 1; fi),0)
KERNEL_LD := x86_64-elf-ld
else
ifeq ($(shell if command -v ld.lld >/dev/null 2>&1; then echo 0; else echo 1; fi),0)
KERNEL_LD := ld.lld
else
ifeq ($(shell if [ "$(HOST_OS)" != Darwin ] && command -v ld >/dev/null 2>&1; then echo 0; else echo 1; fi),0)
KERNEL_LD := ld
else
ifneq ($(wildcard $(ZIG)),)
KERNEL_LD := $(ZIG) ld.lld
endif
endif
endif
endif
endif

CFLAGS := $(TARGET_FLAGS) -Isrc -ffreestanding -fno-stack-protector -fno-pic -O2 -Wall -Wextra
ASFLAGS := $(TARGET_FLAGS) -ffreestanding
LDFLAGS := -m elf_i386 -T linker.ld --build-id=none

BUILD_DIR := build
SRC_DIR := src

OBJS := $(BUILD_DIR)/boot.o $(BUILD_DIR)/kernel.o $(BUILD_DIR)/kernel_text.o $(BUILD_DIR)/kernel_format.o $(BUILD_DIR)/kernel_heap.o $(BUILD_DIR)/gui.o $(BUILD_DIR)/scheduler.o $(BUILD_DIR)/vsh.o $(BUILD_DIR)/terminal_driver_legacy.o $(BUILD_DIR)/virtualfs.o $(BUILD_DIR)/filesystem.o $(BUILD_DIR)/driver_framework.o $(BUILD_DIR)/diskfs.o $(BUILD_DIR)/plugins.o $(BUILD_DIR)/network.o

.PHONY: all clean

all: $(BUILD_DIR)/kernel.elf

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/boot.o: $(SRC_DIR)/arch/x86/boot.S | $(BUILD_DIR)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD_DIR)/kernel.o: $(SRC_DIR)/kernel/kernel.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/kernel_text.o: $(SRC_DIR)/kernel/kernel_text.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/kernel_format.o: $(SRC_DIR)/kernel/kernel_format.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/kernel_heap.o: $(SRC_DIR)/kernel/kernel_heap.c $(SRC_DIR)/kernel/kernel_heap.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/gui.o: $(SRC_DIR)/graphics/gui.c $(SRC_DIR)/graphics/gui.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/scheduler.o: $(SRC_DIR)/kernel/scheduler.c $(SRC_DIR)/kernel/scheduler.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/vsh.o: $(SRC_DIR)/shell/vsh.c | $(BUILD_DIR)
	$(CC) -x c $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/terminal_driver_legacy.o: $(SRC_DIR)/Drivers/Legacy/TerminalDriver.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/virtualfs.o: $(SRC_DIR)/Drivers/Latest/VirtualFS.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/filesystem.o: $(SRC_DIR)/Drivers/Latest/FileSystem.c $(SRC_DIR)/Drivers/Latest/FileSystem.h $(SRC_DIR)/Drivers/Latest/VirtualFS.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/driver_framework.o: $(SRC_DIR)/Drivers/Latest/DriverFramework.c $(SRC_DIR)/Drivers/Latest/DriverFramework.h $(SRC_DIR)/Drivers/DriverState.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/diskfs.o: $(SRC_DIR)/Drivers/Latest/DiskFS.c $(SRC_DIR)/Drivers/Latest/DiskFS.h $(SRC_DIR)/Drivers/Latest/VirtualFS.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/plugins.o: $(SRC_DIR)/Drivers/Latest/Plugins.c $(SRC_DIR)/Drivers/Latest/Plugins.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/network.o: $(SRC_DIR)/Drivers/Latest/Network.c $(SRC_DIR)/Drivers/Latest/Network.h $(SRC_DIR)/Drivers/Latest/DriverFramework.h $(SRC_DIR)/Drivers/DriverState.h $(SRC_DIR)/Drivers/Legacy/TerminalDriver.h $(SRC_DIR)/kernel/kernel_utils.h $(SRC_DIR)/kernel/scheduler.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/kernel.elf: $(OBJS) linker.ld
	@$(KERNEL_LD) --version >/dev/null 2>&1 || { \
		echo "error: ELF linker '$(KERNEL_LD)' not found in PATH."; \
		echo "hint: install an ELF linker (for example i686-elf-ld) or place Zig at '$(ZIG)'."; \
		exit 1; \
	}
	$(KERNEL_LD) $(LDFLAGS) $(OBJS) -o $@

clean:
	rm -rf $(BUILD_DIR)
