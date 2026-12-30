    .section .text
.section .text.__riscv_save_0
.globl __riscv_save_0
__riscv_save_0:
    addi sp, sp, -4
    sw ra, 0(sp)
    jr t0
.section .text.__riscv_save_1
.globl __riscv_save_1
__riscv_save_1:
    addi sp, sp, -8
    sw s0, 0(sp)
    sw ra, 4(sp)
    jr t0
.section .text.__riscv_save_2
.globl __riscv_save_2
__riscv_save_2:
    addi sp, sp, -12
    sw s1, 0(sp)
    sw s0, 4(sp)
    sw ra, 8(sp)
    jr t0
.section .text.__riscv_restore_0
.globl __riscv_restore_0
__riscv_restore_0:
    lw ra, 0(sp)
    addi sp, sp, 4
    ret
.section .text.__riscv_restore_1
.globl __riscv_restore_1
__riscv_restore_1:
    lw s0, 0(sp)
    lw ra, 4(sp)
    addi sp, sp, 8
    ret
.section .text.__riscv_restore_2
.globl __riscv_restore_2
__riscv_restore_2:
    lw s1, 0(sp)
    lw s0, 4(sp)
    lw ra, 8(sp)
    addi sp, sp, 12
    ret
