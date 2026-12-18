    .section .text
    .globl isa_ctx_switch
isa_ctx_switch:
    addi sp, sp, -12
    sw ra, 0(sp)
    sw s0, 4(sp)
    sw s1, 8(sp)
    sub t0, sp, a1
    srli t0, t0, 2
    sb t0, 0(a0)
    mv sp, a2
    lw ra, 0(sp)
    lw s0, 4(sp)
    lw s1, 8(sp)
    addi sp, sp, 12
    ret

    .globl isa_proc_trampoline
isa_proc_trampoline:
    jalr ra, s0, 0
    li a0, 0
    call proc_exit
1:
    j 1b
