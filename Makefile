CROSS   ?= riscv64-unknown-elf-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy

SRC_DIR   := src
BOARD_DIR := $(SRC_DIR)/board
QEMU_DIR  := $(BOARD_DIR)/qemu-riscv32
CH32_DIR  := $(BOARD_DIR)/ch32v003
BUILD_DIR := build

ARCHFLAGS := -march=rv32e_zicsr -mabi=ilp32e
LIBGCC_RV32E := $(shell $(CC) -march=rv32e -mabi=ilp32e -print-libgcc-file-name)

CFLAGS  := $(ARCHFLAGS) -std=c99 -pedantic -Os -ffreestanding -fno-builtin -ffunction-sections -fdata-sections -I$(SRC_DIR) -Wall -Wextra -Werror
LDFLAGS := -nostdlib -Wl,-m,elf32lriscv -Wl,-T,$(QEMU_DIR)/qemu.ld -Wl,--no-relax -Wl,--gc-sections

QEMU       := qemu-system-riscv32
QEMU_CPU   := rv32,e=true,i=false,h=false,m=false,a=false,c=false,f=false,d=false,v=false
QEMU_FLAGS := -machine virt -cpu $(QEMU_CPU) -display none -bios none -kernel $(BUILD_DIR)/rv32nix.elf

ELF := $(BUILD_DIR)/rv32nix.elf
BIN := $(BUILD_DIR)/rv32nix.bin
OBJS := $(BUILD_DIR)/start.o $(BUILD_DIR)/trap.o $(BUILD_DIR)/switch.o \
        $(BUILD_DIR)/kernel.o $(BUILD_DIR)/userland.o $(BUILD_DIR)/filesystem.o \
        $(BUILD_DIR)/process.o $(BUILD_DIR)/hal.o $(BUILD_DIR)/hal_qemu.o \
        $(BUILD_DIR)/hal_ch32v003.o

FORMAT_SRCS := $(SRC_DIR)/*.c $(SRC_DIR)/*.h $(QEMU_DIR)/*.c $(CH32_DIR)/*.c

all: $(ELF) $(BIN)

$(ELF): $(OBJS) $(QEMU_DIR)/qemu.ld $(SRC_DIR)/rv32nix.h
	$(CC) $(ARCHFLAGS) $(LDFLAGS) -o $@ $(OBJS) $(LIBGCC_RV32E)

$(BIN): $(ELF)
	$(OBJCOPY) -O binary $< $@

$(BUILD_DIR)/%.o: $(BOARD_DIR)/%.s | $(BUILD_DIR)
	$(CC) $(ARCHFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: $(QEMU_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: $(CH32_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/kernel.o: $(SRC_DIR)/rv32nix.h $(SRC_DIR)/hal.h $(SRC_DIR)/filesystem.h $(SRC_DIR)/userland.h $(SRC_DIR)/process.h $(SRC_DIR)/syscall.h
$(BUILD_DIR)/userland.o: $(SRC_DIR)/userland.h $(SRC_DIR)/syscall.h
$(BUILD_DIR)/filesystem.o: $(SRC_DIR)/rv32nix.h $(SRC_DIR)/hal.h $(SRC_DIR)/filesystem.h
$(BUILD_DIR)/process.o: $(SRC_DIR)/rv32nix.h $(SRC_DIR)/hal.h $(SRC_DIR)/process.h $(SRC_DIR)/syscall.h
$(BUILD_DIR)/hal.o $(BUILD_DIR)/hal_qemu.o $(BUILD_DIR)/hal_ch32v003.o: $(SRC_DIR)/hal.h

$(BUILD_DIR):
	mkdir -p $@

run: $(ELF)
	$(QEMU) $(QEMU_FLAGS) -chardev stdio,id=ser0 -serial chardev:ser0

test: $(ELF)
	python3 test/test_rv32nix.py

format:
	astyle --options=.astylerc $(FORMAT_SRCS)

check-format:
	@out=$$(astyle --options=.astylerc --dry-run $(FORMAT_SRCS)); \
	if echo "$$out" | grep -q '^Formatted'; then \
		echo "$$out"; \
		echo "Formatting differs; run make format"; \
		exit 1; \
	fi

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all run test format check-format clean
