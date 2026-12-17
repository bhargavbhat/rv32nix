    .section .text
    .globl ctx_switch
ctx_switch:
    addi sp, sp, -12
    sw ra, 0(sp)
    sw s0, 4(sp)
    sw s1, 8(sp)
    sw sp, 0(a0)
    mv sp, a1
    lw ra, 0(sp)
    lw s0, 4(sp)
    lw s1, 8(sp)
    addi sp, sp, 12
    ret

    .globl proc_trampoline
proc_trampoline:
    jalr ra, s0, 0
    li a0, 0
    call proc_exit
1:
    j 1b
