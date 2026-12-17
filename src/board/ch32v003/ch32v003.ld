ENTRY(_start)

MEMORY {
    flash (rx)  : ORIGIN = 0x00000000, LENGTH = 16K
    ram (rwx)   : ORIGIN = 0x20000000, LENGTH = 2K
}

SECTIONS {
    .text : {
        *(.text.start)
        *(.text .text.*)
        *(.rodata .rodata.*)
        *(.srodata .srodata.*)
    } >flash

    .data : {
        . = ALIGN(4);
        _sdata = .;
        *(.data .data.*)
        *(.sdata .sdata.*)
        . = ALIGN(4);
        _edata = .;
    } >ram AT>flash
    _sidata = LOADADDR(.data);

    .bss : {
        . = ALIGN(4);
        _bss_start = .;
        *(.bss .bss.*)
        *(.sbss .sbss.*)
        *(COMMON)
        . = ALIGN(4);
        _bss_end = .;
    } >ram

    _end = .;

    .stack (NOLOAD) : {
        . = ALIGN(4);
        _stack_bottom = .;
        . = ORIGIN(ram) + LENGTH(ram);
        _stack_top = .;
    } >ram
}

ASSERT(_start == 0x00000000, "_start must be at flash base 0x00000000")
