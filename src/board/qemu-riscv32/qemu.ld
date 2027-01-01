ENTRY(_start)

MEMORY
{
    rom (rx) : ORIGIN = 0x80000000, LENGTH = 64K
    storage (rw) : ORIGIN = 0x80010000, LENGTH = 1024
    sdstore (rw) : ORIGIN = 0x80010400, LENGTH = 4096
    proc_ram (rwx) : ORIGIN = 0x80008000, LENGTH = 768
    kernel_ram (rwx) : ORIGIN = 0x80008680, LENGTH = 384
}

SECTIONS
{
    .text : {
        _stext = .;
        *(.text.start)
        *(.text .text.*)
        *(.rodata .rodata.*)
        *(.srodata .srodata.*)
        _etext = .;
    } >rom

    .storage (NOLOAD) : {
        _storage_start = .;
        . = . + 1024;
        _storage_end = .;
    } >storage

    .sdstore (NOLOAD) : {
        _sd_start = .;
        . = . + 4096;
        _sd_end = .;
    } >sdstore

    .ubss (NOLOAD) : {
        . = ALIGN(4);
        _proc_start = .;
        _stack_bottom = .;
        _proc_bss_start = .;
        *(.ubss .ubss.*)
        . = ALIGN(4);
        _proc_bss_end = .;
        _proc_end = .;
        _stack_top = _stack_bottom + 256;
    } >proc_ram

    .istack (NOLOAD) : {
        . = ALIGN(4);
        _istack_bottom = .;
        . = . + 104;
        _istack_top = .;
    } >kernel_ram

    .data : {
        . = ALIGN(4);
        _sdata = .;
        *(.data .data.*)
        *(.sdata .sdata.*)
        . = ALIGN(4);
        _edata = .;
    } >kernel_ram
    _sidata = LOADADDR(.data);

    .bss : {
        . = ALIGN(4);
        _bss_start = .;
        *(.bss .bss.*)
        *(.sbss .sbss.*)
        *(COMMON)
        . = ALIGN(4);
        _bss_end = .;
    } >kernel_ram

    _kernel_start = ORIGIN(kernel_ram);
    _gp = ORIGIN(proc_ram) + 0x400;
    __global_pointer$ = _gp;
    _kernel_end = _bss_end;
    _end = _bss_end;
}

ASSERT(_start == 0x80000000, "_start must be at DRAM base 0x80000000")
ASSERT(_storage_start == 0x80010000, "storage base")
ASSERT(_storage_end == 0x80010400, "storage end")
ASSERT(_sd_start == 0x80010400, "sd base")
ASSERT(_sd_end == 0x80011400, "sd end")
ASSERT((_etext - _stext) + (_edata - _sdata) <= 12288, "firmware exceeds 10 KiB flash")
ASSERT(_etext <= _storage_start, "firmware overlaps storage")
ASSERT(_sidata + (_edata - _sdata) <= _storage_start, "firmware data overlaps storage")
ASSERT(_storage_end <= _sd_start, "storage overlaps sd store")
ASSERT(_kernel_end - _kernel_start <= 384, "kernel_ram overflow")
ASSERT(_proc_end - _proc_start <= 768, "proc_ram overflow")
ASSERT((_proc_end - _proc_start) + (_kernel_end - _kernel_start) <= 1152, "linked SRAM exceeds 1152 bytes")
ASSERT(_edata == _sdata, "no initialized data by design")
ASSERT(_stack_bottom == ORIGIN(proc_ram), "stack region base")
ASSERT(_bss_start == _istack_top, "kctx placement")
