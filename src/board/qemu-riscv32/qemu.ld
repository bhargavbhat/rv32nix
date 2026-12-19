ENTRY(_start)

MEMORY
{
    rom (rx) : ORIGIN = 0x80000000, LENGTH = 64K
    storage (rw) : ORIGIN = 0x80010000, LENGTH = 2048
    proc_ram (rwx) : ORIGIN = 0x80004000, LENGTH = 384
    free_ram (rwx) : ORIGIN = 0x80004180, LENGTH = 1280
    kernel_ram (rwx) : ORIGIN = 0x80004680, LENGTH = 384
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
        . = . + 2048;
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
        _stack_top = _stack_bottom + 128;
    } >proc_ram

    .istack (NOLOAD) : {
        . = ALIGN(4);
        _istack_bottom = .;
        . = . + 128;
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
    _kernel_end = _bss_end;
    _end = _bss_end;
}

ASSERT(_start == 0x80000000, "_start must be at DRAM base 0x80000000")
ASSERT(_storage_start == 0x80010000, "storage base")
ASSERT(_storage_end == 0x80010800, "storage end")
ASSERT(_kernel_end - _kernel_start <= 384, "kernel_ram overflow")
ASSERT(_proc_end - _proc_start <= 384, "proc_ram overflow")
ASSERT(_stack_bottom == ORIGIN(proc_ram), "stack region base")
ASSERT(_bss_start == _istack_top, "kctx placement")
