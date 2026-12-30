#!/usr/bin/env python3
"""Build-time geometry gate for rv32nix.

Validates the board media descriptors (rv32fs_media / rv32sd_media) and the
hal_ops table read back from the linked ELF, so geometry mistakes fail the
build instead of being checked at runtime. Descriptor field offsets mirror
struct rv32ftl_media / struct hal_ops in src/rv32ftl.h and src/hal.h.
"""
import os
import struct
import subprocess
import sys

EXPECTED_RWW = {"qemu-riscv32": 1, "ch32v003": 2}  # SAFE, NONE
# Board HAL callback symbols the core calls; timer_enable is included for
# presence listing but is allowed to be absent (seam permits NULL).
BOARD_CALLBACK_PREFIX = {"qemu-riscv32": "qemu", "ch32v003": "ch32"}
CALLBACK_SUFFIXES = ["console_init", "console_putc", "console_getc",
                     "timer_irq", "gpio_configure", "gpio_write",
                     "gpio_read", "gpio_valid"]
RECORD_SIZE = 64
PROGRAM_UNIT = 2
RECORD_SHIFT = 6
ERASED_BYTE = 0xFF


def is_pow2(v):
    return v > 0 and (v & (v - 1)) == 0


def validate_media(name, f, expected_volume, expected_rww, expected_context):
    """f: dict of descriptor fields. Returns list of error strings."""
    errs = []
    vol = f["volume_bytes"]
    if not is_pow2(vol) or vol < 128 or vol > 8192:
        errs.append(f"{name}: volume_bytes {vol} not pow2 in 128..8192")
    if expected_volume is not None and vol != expected_volume:
        errs.append(f"{name}: volume_bytes {vol} != region size {expected_volume}")
    if f["record_size"] != RECORD_SIZE:
        errs.append(f"{name}: record_size {f['record_size']} != {RECORD_SIZE}")
    if f["program_unit"] != PROGRAM_UNIT:
        errs.append(f"{name}: program_unit {f['program_unit']} != {PROGRAM_UNIT}")
    if f["record_shift"] != RECORD_SHIFT:
        errs.append(f"{name}: record_shift {f['record_shift']} != {RECORD_SHIFT}")
    if f["erased_byte"] != ERASED_BYTE:
        errs.append(f"{name}: erased_byte {f['erased_byte']:#x} != {ERASED_BYTE:#x}")
    if f["rww"] != expected_rww:
        errs.append(f"{name}: rww {f['rww']} != expected {expected_rww}")
    if f["read16"] == 0:
        errs.append(f"{name}: read16 is null")
    if f["program16"] == 0:
        errs.append(f"{name}: program16 is null")
    if expected_context is not None and f["context"] != expected_context:
        errs.append(f"{name}: context {f['context']:#x} != expected {expected_context:#x}")
    return errs


def validate_hal_ops(ptrs):
    """ptrs: list of callback addresses in hal_ops order. timer_enable (idx 3)
    may be null per the HAL seam; all others must be present."""
    names = ["console_init", "console_putc", "console_getc", "timer_enable",
             "timer_irq", "gpio_configure", "gpio_write", "gpio_read",
             "gpio_valid"]
    errs = []
    for i, name in enumerate(names):
        if name == "timer_enable":
            continue
        if i >= len(ptrs) or ptrs[i] == 0:
            errs.append(f"hal_ops.{name} is null")
    return errs


class ElfImage:
    def __init__(self, path):
        with open(path, "rb") as fh:
            self.data = fh.read()
        if len(self.data) < 52 or self.data[:4] != b"\x7fELF" or self.data[4] != 1:
            raise ValueError("not a 32-bit ELF")
        (self.shoff,) = struct.unpack_from("<I", self.data, 32)
        (self.shentsize, self.shnum) = struct.unpack_from("<HH", self.data, 46)
        self.sections = []
        for i in range(self.shnum):
            off = self.shoff + i * self.shentsize
            (_name, shtype, _flags, addr, offset, size) = struct.unpack_from(
                "<IIIIII", self.data, off)
            if shtype == 1 and size > 0:  # SHT_PROGBITS only (text may be at 0)
                self.sections.append((addr, offset, size))

    def read(self, addr, size):
        for base, offset, ssize in self.sections:
            if base <= addr and addr + size <= base + ssize:
                o = offset + (addr - base)
                return self.data[o:o + size]
        raise ValueError(f"address {addr:#x} not in any section")

    def u32(self, addr):
        return struct.unpack("<I", self.read(addr, 4))[0]

    def u16(self, addr):
        return struct.unpack("<H", self.read(addr, 2))[0]


def symbols(elf_path, nm):
    out = subprocess.check_output([nm, elf_path], text=True)
    syms = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3:
            try:
                syms[parts[-1]] = int(parts[0], 16)
            except ValueError:
                pass
    return syms


def parse_media(img, addr):
    f = {}
    f["volume_bytes"] = img.u32(addr)
    f["record_size"] = img.u16(addr + 4)
    f["program_unit"] = img.u16(addr + 6)
    f["record_shift"] = img.u16(addr + 8)
    raw = img.read(addr + 10, 2)
    f["erased_byte"] = raw[0]
    f["rww"] = raw[1]
    f["context"] = img.u32(addr + 12)
    f["init"] = img.u32(addr + 16)
    f["read16"] = img.u32(addr + 20)
    f["program16"] = img.u32(addr + 24)
    f["erase_block"] = img.u32(addr + 28)
    return f


def main(argv):
    board = None
    elf_path = None
    for arg in argv[1:]:
        if arg.startswith("--board="):
            board = arg.split("=", 1)[1]
        elif not arg.startswith("--"):
            elf_path = arg
    if board not in EXPECTED_RWW or elf_path is None:
        print("usage: check_geom.py --board=<board> <elf>", file=sys.stderr)
        return 2
    nm = os.environ.get("NM", "riscv64-unknown-elf-nm")
    try:
        img = ElfImage(elf_path)
        syms = symbols(elf_path, nm)
        for required in ("rv32fs_media", "rv32sd_media",
                         "_storage_start", "_storage_end", "_sd_start",
                         "_sd_end"):
            if required not in syms:
                print(f"check-geom: missing symbol {required}", file=sys.stderr)
                return 1
        errs = []
        storage_size = syms["_storage_end"] - syms["_storage_start"]
        sd_size = syms["_sd_end"] - syms["_sd_start"]
        for name, size_sym, ctx_sym in (
                ("rv32fs_media", storage_size, syms["_storage_start"]),
                ("rv32sd_media", sd_size, syms["_sd_start"])):
            fields = parse_media(img, syms[name])
            errs += validate_media(name, fields, size_sym,
                                   EXPECTED_RWW[board], ctx_sym)
        if "hal_ops" in syms:
            ptrs = [img.u32(syms["hal_ops"] + 4 * i) for i in range(9)]
            errs += validate_hal_ops(ptrs)
        else:
            # LTO resolved the const hal_ops table away; validate the board
            # callback symbols it would have pointed at instead.
            prefix = BOARD_CALLBACK_PREFIX[board]
            for suffix in CALLBACK_SUFFIXES:
                if f"{prefix}_{suffix}" not in syms:
                    errs.append(f"hal_ops.{suffix}: symbol {prefix}_{suffix} missing")
    except (ValueError, struct.error, subprocess.CalledProcessError, OSError) as exc:
        print(f"check-geom: {exc}", file=sys.stderr)
        return 1
    if errs:
        for err in errs:
            print(f"check-geom: {err}", file=sys.stderr)
        return 1
    print(f"check-geom: geometry OK for {board} ({elf_path})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
