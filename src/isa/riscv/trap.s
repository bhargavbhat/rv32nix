    .section .text
    .align 4
    .globl trap_entry
trap_entry:
    csrrw sp, mscratch, sp
    addi sp, sp, -48
    sw x1, 0(sp)
    sw x5, 4(sp)
    sw x6, 8(sp)
    sw x7, 12(sp)
    sw x10, 16(sp)
    sw x11, 20(sp)
    sw x12, 24(sp)
    sw x13, 28(sp)
    sw x14, 32(sp)
    sw x15, 36(sp)
    sw x8, 40(sp)
    sw x9, 44(sp)
    la x5, _istack_bottom
    bltu sp, x5, trap_bad
    mv a0, sp
    call trap_handler
    lw x1, 0(sp)
    lw x5, 4(sp)
    lw x6, 8(sp)
    lw x7, 12(sp)
    lw x10, 16(sp)
    lw x11, 20(sp)
    lw x12, 24(sp)
    lw x13, 28(sp)
    lw x14, 32(sp)
    lw x15, 36(sp)
    lw x8, 40(sp)
    lw x9, 44(sp)
    addi sp, sp, 48
    csrrw sp, mscratch, sp
    mret
trap_bad:
    j trap_bad
