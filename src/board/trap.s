    .section .text
    .align 4
    .globl trap_entry
trap_entry:
    csrrw sp, mscratch, sp
    addi sp, sp, -64
    .irp r, 1,3,4,5,6,7,8,9,10,11,12,13,14,15
    sw x\r, \r*4(sp)
    .endr
    addi x5, sp, 64
    sw x5, 8(sp)
    la x5, _istack_bottom
    bltu sp, x5, trap_bad
    mv a0, sp
    call trap_handler
    .irp r, 1,3,4,5,6,7,8,9,10,11,12,13,14,15
    lw x\r, \r*4(sp)
    .endr
    addi sp, sp, 64
    csrrw sp, mscratch, sp
    mret
trap_bad:
    j trap_bad
