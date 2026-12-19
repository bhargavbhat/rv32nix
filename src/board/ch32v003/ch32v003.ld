ENTRY(_start)

MEMORY
{
    flash (rx) : ORIGIN = 0x00000000, LENGTH = 15360
    storage (rw) : ORIGIN = 0x00003c00, LENGTH = 1024
    proc_ram (rwx) : ORIGIN = 0x20000000, LENGTH = 320
    free_ram (rwx) : ORIGIN = 0x20000180, LENGTH = 1280
    kernel_ram (rwx) : ORIGIN = 0x20000680, LENGTH = 192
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
    } >flash

    .storage (NOLOAD) : {
        _storage_start = .;
        . = . + 1024;
        _storage_end = .;
    } >storage

    .ubss (NOLOAD) : {
        . = ALIGN(4);
        _proc_start = .;
        _stack_bottom = .;
        _proc_bss_start = .;
        *(.ubss .ubss.*)
        . = ALIGN(4);
        _proc_bss_end = .;
        _proc_end = .;
        _stack_top = _stack_bottom + 112;
    } >proc_ram

    .istack (NOLOAD) : {
        . = ALIGN(4);
        _istack_bottom = .;
        . = . + 96;
        _istack_top = .;
    } >kernel_ram

    .data : {
        . = ALIGN(4);
        _sdata = .;
        *(.data .data.*)
        *(.sdata .sdata.*)
        . = ALIGN(4);
        _edata = .;
    } >kernel_ram AT>flash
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
    _kernel_end = _bss_end;
    _end = _bss_end;
}

ASSERT(_start == 0x00000000, "_start must be at flash base 0x00000000")
ASSERT(_storage_start == 0x00003c00, "storage base")
ASSERT(_storage_end == 0x00004000, "storage end")
ASSERT(_etext <= 0x00003c00, "firmware overlaps storage")
ASSERT(_kernel_end - _kernel_start <= 192, "kernel_ram overflow")
ASSERT(_proc_end - _proc_start <= 320, "proc_ram overflow")
ASSERT(_stack_bottom == ORIGIN(proc_ram), "stack region base")
ASSERT(_bss_start == _istack_top, "kctx placement")
