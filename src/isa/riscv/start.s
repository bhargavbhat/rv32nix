    .section .text.start
    .globl _start
_start:
    .option push
    .option norelax
    la gp, _gp
    .option pop
    la sp, _stack_top
    la t0, _istack_top
    csrw mscratch, t0
    la t0, trap_entry
    csrw mtvec, t0
    csrw mie, zero
    la t0, _bss_start
    la t1, _bss_end
    call clear_bss
    la t0, _proc_bss_start
    la t1, _proc_bss_end
    call clear_bss
    call main
5:
    j 5b
clear_bss:
    sw zero, 0(t0)
    addi t0, t0, 4
    bltu t0, t1, clear_bss
    ret
