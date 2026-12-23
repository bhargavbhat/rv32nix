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
    la t0, _sidata
    la t1, _sdata
    la t2, _edata
1:
    bgeu t1, t2, 2f
    lw a3, 0(t0)
    sw a3, 0(t1)
    addi t0, t0, 4
    addi t1, t1, 4
    j 1b
2:
    la t0, _bss_start
    la t1, _bss_end
1:
    bgeu t0, t1, 3f
    sw zero, 0(t0)
    addi t0, t0, 4
    j 1b
3:
    la t0, _proc_bss_start
    la t1, _proc_bss_end
1:
    bgeu t0, t1, 4f
    sw zero, 0(t0)
    addi t0, t0, 4
    j 1b
4:
    call main
5:
    j 5b
