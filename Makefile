CROSS   ?= riscv64-unknown-elf-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
STRIP   := $(CROSS)strip
SIZE    := $(CROSS)size

SRC_DIR   := src
BOARD_DIR := $(SRC_DIR)/board
ISA_BASE  := $(SRC_DIR)/isa
BUILD_DIR ?= build
BOARD     ?= qemu-riscv32
ISA       ?= riscv

ifeq ($(ISA),riscv)
ISA_DIR    := $(ISA_BASE)/riscv
ARCHFLAGS  := -march=rv32ec_zicsr -mabi=ilp32e -msmall-data-limit=512 -mrelax
LDFLAGS    = -nostdlib $(OPTFLAGS) -Wl,-m,elf32lriscv -Wl,--gc-sections -Wl,--relax -flto
ISA_ASRC   := start.s trap.s switch.s
else
$(error unsupported ISA $(ISA))
endif

ifeq ($(BOARD),qemu-riscv32)
BOARD_CSRC     := $(BOARD_DIR)/qemu-riscv32/hal_qemu.c
BOARD_LDSCRIPT := $(BOARD_DIR)/qemu-riscv32/qemu.ld
BOARD_CFLAGS   :=
else ifeq ($(BOARD),ch32v003)
BOARD_CSRC     := $(BOARD_DIR)/ch32v003/hal_ch32v003.c
BOARD_LDSCRIPT := $(BOARD_DIR)/ch32v003/ch32v003.ld
BOARD_CFLAGS   :=
else
$(error unsupported BOARD $(BOARD))
endif

ifeq ($(OPTFLAGS),)
OPTFLAGS := -Oz -fconserve-stack -msave-restore \
            -fno-expensive-optimizations -fno-tree-loop-im \
            -fno-move-loop-invariants -fno-tree-forwprop \
            -fno-tree-coalesce-vars -fno-tree-phiprop \
            -fno-tree-tail-merge -fno-reorder-functions \
            -malign-data=natural -fno-tree-sink \
            -fno-tree-loop-ivcanon -fno-tree-ch \
            -flto-partition=none -fno-caller-saves \
            --param=max-inline-insns-auto=96 -fno-ipa-pure-const \
            -fno-delete-null-pointer-checks
endif

FLASH_LIMIT := 12288
SRAM_LIMIT  := 1152

WARNFLAGS := -Wall -Wextra -Werror -Wshadow -Wstrict-prototypes \
             -Wmissing-prototypes -Wold-style-definition -Wcast-align \
             -Wcast-qual -Wpointer-arith -Wwrite-strings -Wundef \
             -Wredundant-decls -Wnested-externs -Wsign-compare -Wformat=2 \
             -Wconversion -Wsign-conversion -Wstack-usage=96 \
             -Wframe-larger-than=96

CFLAGS := $(ARCHFLAGS) -std=c99 -pedantic $(OPTFLAGS) $(BOARD_CFLAGS) -ffreestanding -fno-builtin \
          -fno-ident -fno-stack-protector -fno-common -fno-pic -fno-pie \
          -fno-asynchronous-unwind-tables -fno-unwind-tables \
          -fmerge-all-constants -fipa-icf -fno-jump-tables \
          -falign-functions=1 -falign-jumps=1 -falign-loops=1 -falign-labels=1 \
          -ffunction-sections -fdata-sections -I$(SRC_DIR) -I$(ISA_DIR) \
          $(WARNFLAGS) -flto

QEMU       := qemu-system-riscv32
QEMU_CPU   := rv32,e=true,i=false,h=false,m=false,a=false,c=true,f=false,d=false,v=false
QEMU_FLAGS := -machine virt -cpu $(QEMU_CPU) -display none -bios none -kernel $(BUILD_DIR)/rv32nix.elf

ELF  := $(BUILD_DIR)/rv32nix.elf
BIN  := $(BUILD_DIR)/rv32nix.bin
OBJS := $(addprefix $(BUILD_DIR)/,$(ISA_ASRC:.s=.o)) \
        $(BUILD_DIR)/uhelp.o $(BUILD_DIR)/userland.o $(BUILD_DIR)/kernel.o \
        $(BUILD_DIR)/ubox.o $(BUILD_DIR)/process.o $(BUILD_DIR)/hal.o \
        $(BUILD_DIR)/board_hal.o $(BUILD_DIR)/rv32fs.o

FORMAT_SRCS := $(wildcard $(SRC_DIR)/*.c $(SRC_DIR)/*.h \
               $(SRC_DIR)/isa/*/*.c $(SRC_DIR)/isa/*/*.h $(BOARD_DIR)/*/*.c)

all: $(ELF) $(BIN) check-size check-geom

$(ELF): $(OBJS) $(BOARD_LDSCRIPT) $(SRC_DIR)/rv32nix.h
	$(CC) $(ARCHFLAGS) $(LDFLAGS) -Wl,-T,$(BOARD_LDSCRIPT) \
		-o $@ $(OBJS)

$(BIN): $(ELF)
	$(OBJCOPY) --strip-all -R .comment -O binary $< $@

release: $(ELF)
	$(STRIP) --strip-all -R .comment -R .note -o $(BUILD_DIR)/rv32nix.stripped.elf $(ELF)

stack:
	@mkdir -p build/stack
	@for f in $(SRC_DIR)/*.c $(APP_SRCS) $(BOARD_CSRC); do \
		$(CC) $(filter-out -flto,$(CFLAGS)) -fno-lto -fstack-usage -c $$f -o build/stack/$$(basename $$f .c).o || exit 1; \
	done
	@cat build/stack/*.su

analyze:
	@$(MAKE) BUILD_DIR=build/analyze CFLAGS="$(CFLAGS) -fanalyzer" all

size: $(ELF)
	$(SIZE) $(ELF)

check-size: $(ELF)
	@flash=$$($(SIZE) $< | awk 'NR == 2 { print $$1 + $$2 }'); \
	if [ "$$flash" -gt "$(FLASH_LIMIT)" ]; then \
		echo "flash usage $$flash B exceeds $(FLASH_LIMIT) B" >&2; \
		exit 1; \
	fi; \
	sram=$$($(SIZE) -A $< | awk '$$1 == ".data" || $$1 == ".bss" || \
		$$1 == ".ubss" || $$1 == ".sbss" || $$1 == ".proc_bss" || \
		$$1 == ".istack" { total += $$2 } END { print total + 0 }'); \
	if [ "$$sram" -gt "$(SRAM_LIMIT)" ]; then \
		echo "linked SRAM usage $$sram B exceeds $(SRAM_LIMIT) B" >&2; \
		exit 1; \
	fi

check-geom: $(ELF)
	@python3 test/check_geom.py --board=$(BOARD) $(ELF)

$(BUILD_DIR)/%.o: $(ISA_DIR)/%.s | $(BUILD_DIR)
	$(CC) $(ARCHFLAGS) -c $< -o $@

VPATH := $(SRC_DIR) $(ISA_DIR) $(BOARD_DIR)/$(BOARD)

$(BUILD_DIR)/%.o: %.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/board_hal.o: $(BOARD_CSRC) $(SRC_DIR)/rv32ftl.h $(SRC_DIR)/config.h \
	$(SRC_DIR)/hal.h $(SRC_DIR)/hal_core.h $(SRC_DIR)/kctx.h $(SRC_DIR)/isa.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/kernel.o: $(SRC_DIR)/rv32nix.h $(SRC_DIR)/hal.h $(SRC_DIR)/hal_core.h \
	$(SRC_DIR)/config.h $(SRC_DIR)/kctx.h $(SRC_DIR)/isa.h $(ISA_DIR)/isa_impl.h \
	$(SRC_DIR)/rv32fs.h $(SRC_DIR)/rv32ftl.h \
	$(SRC_DIR)/userland.h $(SRC_DIR)/process.h $(SRC_DIR)/syscall.h
$(BUILD_DIR)/ubox.o: $(SRC_DIR)/ubox.c $(SRC_DIR)/applets.h $(SRC_DIR)/uapi.h \
		$(SRC_DIR)/userland.h $(SRC_DIR)/syscall.h $(SRC_DIR)/config.h \
		$(SRC_DIR)/kctx.h $(SRC_DIR)/process.h $(SRC_DIR)/rv32fs.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/userland.o: $(SRC_DIR)/userland.h $(SRC_DIR)/uapi.h $(SRC_DIR)/applets.h \
		$(SRC_DIR)/syscall.h $(SRC_DIR)/config.h $(SRC_DIR)/process.h \
		$(SRC_DIR)/kctx.h $(SRC_DIR)/rv32fs.h $(SRC_DIR)/hal_core.h
$(BUILD_DIR)/uhelp.o: $(SRC_DIR)/userland.h $(SRC_DIR)/uapi.h $(SRC_DIR)/syscall.h $(SRC_DIR)/config.h
$(BUILD_DIR)/rv32fs.o: $(SRC_DIR)/rv32nix.h $(SRC_DIR)/hal.h $(SRC_DIR)/hal_core.h \
	$(SRC_DIR)/config.h $(SRC_DIR)/rv32fs.h $(SRC_DIR)/rv32ftl.h $(SRC_DIR)/syscall.h \
	$(SRC_DIR)/kctx.h $(SRC_DIR)/process.h $(SRC_DIR)/userland.h $(SRC_DIR)/isa.h \
	$(ISA_DIR)/isa_impl.h
$(BUILD_DIR)/process.o: $(SRC_DIR)/rv32nix.h $(SRC_DIR)/hal.h $(SRC_DIR)/hal_core.h \
	$(SRC_DIR)/config.h $(SRC_DIR)/kctx.h $(SRC_DIR)/rv32fs.h $(SRC_DIR)/rv32ftl.h \
	$(SRC_DIR)/isa.h $(ISA_DIR)/isa_impl.h $(SRC_DIR)/process.h $(SRC_DIR)/syscall.h
$(BUILD_DIR)/hal.o: $(SRC_DIR)/hal.h $(SRC_DIR)/kctx.h $(SRC_DIR)/config.h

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

.PHONY: all run test ch32 release stack analyze size check-size check-geom format check-format clean
