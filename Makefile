CROSS   ?= riscv64-unknown-elf-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
STRIP   := $(CROSS)strip

SRC_DIR   := src
BOARD_DIR := $(SRC_DIR)/board
ISA_BASE  := $(SRC_DIR)/isa
BUILD_DIR ?= build
BOARD     ?= qemu-riscv32
ISA       ?= riscv

ifeq ($(ISA),riscv)
ISA_DIR    := $(ISA_BASE)/riscv
ARCHFLAGS  := -march=rv32ec_zicsr -mabi=ilp32e -msmall-data-limit=512 -mrelax
LIBGCC     := $(shell $(CC) -march=rv32ec -mabi=ilp32e -print-libgcc-file-name)
LDFLAGS    := -nostdlib -Os -Wl,-m,elf32lriscv -Wl,--gc-sections -flto
ISA_ASRC   := start.s trap.s switch.s
else
$(error unsupported ISA $(ISA))
endif

ifeq ($(BOARD),qemu-riscv32)
BOARD_CSRC     := $(BOARD_DIR)/qemu-riscv32/hal_qemu.c
BOARD_LDSCRIPT := $(BOARD_DIR)/qemu-riscv32/qemu.ld
else ifeq ($(BOARD),ch32v003)
BOARD_CSRC     := $(BOARD_DIR)/ch32v003/hal_ch32v003.c
BOARD_LDSCRIPT := $(BOARD_DIR)/ch32v003/ch32v003.ld
else
$(error unsupported BOARD $(BOARD))
endif

CFLAGS := $(ARCHFLAGS) -std=c99 -pedantic -Os -ffreestanding -fno-builtin \
          -ffunction-sections -fdata-sections -I$(SRC_DIR) -I$(ISA_DIR) \
          -Wall -Wextra -Werror -flto

QEMU       := qemu-system-riscv32
QEMU_CPU   := rv32,e=true,i=false,h=false,m=false,a=false,c=true,f=false,d=false,v=false
QEMU_FLAGS := -machine virt -cpu $(QEMU_CPU) -display none -bios none -kernel $(BUILD_DIR)/rv32nix.elf

ELF  := $(BUILD_DIR)/rv32nix.elf
BIN  := $(BUILD_DIR)/rv32nix.bin
OBJS := $(addprefix $(BUILD_DIR)/,$(ISA_ASRC:.s=.o)) \
        $(BUILD_DIR)/kernel.o $(BUILD_DIR)/userland.o $(BUILD_DIR)/rv32fs.o \
        $(BUILD_DIR)/process.o $(BUILD_DIR)/hal.o $(BUILD_DIR)/board_hal.o

FORMAT_SRCS := $(wildcard $(SRC_DIR)/*.c $(SRC_DIR)/*.h \
               $(SRC_DIR)/isa/*/*.c $(SRC_DIR)/isa/*/*.h $(BOARD_DIR)/*/*.c)

all: $(ELF) $(BIN)

$(ELF): $(OBJS) $(BOARD_LDSCRIPT) $(SRC_DIR)/rv32nix.h
	$(CC) $(ARCHFLAGS) -nostdlib $(LDFLAGS) -Wl,-T,$(BOARD_LDSCRIPT) \
		-o $@ $(OBJS) $(LIBGCC)

$(BIN): $(ELF)
	$(OBJCOPY) --strip-all -O binary $< $@

release: $(ELF)
	$(STRIP) --strip-all -o $(BUILD_DIR)/rv32nix.stripped.elf $(ELF)

$(BUILD_DIR)/%.o: $(ISA_DIR)/%.s | $(BUILD_DIR)
	$(CC) $(ARCHFLAGS) -c $< -o $@

VPATH := $(SRC_DIR) $(ISA_DIR) $(BOARD_DIR)/$(BOARD)

$(BUILD_DIR)/%.o: %.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/board_hal.o: $(BOARD_CSRC) $(SRC_DIR)/rv32ftl.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/kernel.o: $(SRC_DIR)/rv32nix.h $(SRC_DIR)/hal.h $(SRC_DIR)/hal_core.h \
	$(SRC_DIR)/kctx.h $(SRC_DIR)/isa.h $(ISA_DIR)/isa_impl.h \
	$(SRC_DIR)/rv32fs.h $(SRC_DIR)/rv32fs_geom.h $(SRC_DIR)/rv32ftl.h \
	$(SRC_DIR)/userland.h $(SRC_DIR)/process.h $(SRC_DIR)/syscall.h
$(BUILD_DIR)/userland.o: $(SRC_DIR)/userland.h $(SRC_DIR)/syscall.h
$(BUILD_DIR)/rv32fs.o: $(SRC_DIR)/rv32nix.h $(SRC_DIR)/hal.h $(SRC_DIR)/hal_core.h \
	$(SRC_DIR)/rv32fs.h $(SRC_DIR)/rv32fs_geom.h $(SRC_DIR)/rv32ftl.h $(SRC_DIR)/syscall.h
$(BUILD_DIR)/process.o: $(SRC_DIR)/rv32nix.h $(SRC_DIR)/hal.h $(SRC_DIR)/hal_core.h \
	$(SRC_DIR)/kctx.h $(SRC_DIR)/rv32fs.h $(SRC_DIR)/rv32fs_geom.h $(SRC_DIR)/rv32ftl.h \
	$(SRC_DIR)/isa.h $(ISA_DIR)/isa_impl.h $(SRC_DIR)/process.h $(SRC_DIR)/syscall.h
$(BUILD_DIR)/hal.o: $(SRC_DIR)/hal.h $(SRC_DIR)/kctx.h

$(BUILD_DIR):
	mkdir -p $@

run: $(ELF)
	$(QEMU) $(QEMU_FLAGS) -chardev stdio,id=ser0 -serial chardev:ser0

test: $(ELF)
	python3 test/test_rv32nix.py

ch32:
	$(MAKE) BOARD=ch32v003 BUILD_DIR=build/ch32v003 all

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

.PHONY: all run test ch32 release format check-format clean
