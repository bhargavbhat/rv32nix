#pragma once
#include <stdint.h>
#include <stddef.h>

enum
{
    ISA_STACK_ALIGN = 4
};

struct trap_frame
{
    uint32_t x1;
    uint32_t x5;
    uint32_t x6;
    uint32_t x7;
    uint32_t x10;
    uint32_t x11;
    uint32_t x12;
    uint32_t x13;
    uint32_t x14;
    uint32_t x15;
    uint32_t x8;
    uint32_t x9;
};

typedef char trap_frame_size_ok[(sizeof(struct trap_frame) == 48) ? 1 : -1];

static inline uintptr_t isa_read_sp(void)
{
    uintptr_t sp;
    __asm__ volatile("mv %0, sp" : "=r"(sp));
    return sp;
}
static inline uint32_t isa_read_cycle(void)
{
    uint32_t v;
    __asm__ volatile("csrr %0, mcycle" : "=r"(v));
    return v;
}
static inline uint8_t isa_ctx_init(uint32_t *stack_top, void (*entry)(void))
{
    struct trap_frame *f = (struct trap_frame *)(stack_top - 12);
    uint32_t *w = (uint32_t *)f;
    int i;
    (void)entry;
    for (i = 0; i < 12; i++)
        w[i] = 0;
    return 12;
}

static inline void isa_trap_set_epc(uintptr_t v)
{
    __asm__ volatile("csrw mepc, %0" ::"r"(v));
}
static inline uintptr_t isa_read_mscratch(void)
{
    uintptr_t v;
    __asm__ volatile("csrr %0, mscratch" : "=r"(v));
    return v;
}
static inline void isa_write_mscratch(uintptr_t v)
{
    __asm__ volatile("csrw mscratch, %0" ::"r"(v));
}
static inline void isa_raise_soft_irq(void)
{
    uint32_t v = 0x08u;
    __asm__ volatile("csrs mip, %0" ::"r"(v));
}
static inline void isa_enable_soft_irq(void)
{
    uint32_t v = 0x08u;
    __asm__ volatile("csrs mie, %0" ::"r"(v));
}
static inline void isa_clear_soft_irq(void)
{
    uint32_t v = 0x08u;
    __asm__ volatile("csrc mip, %0" ::"r"(v));
}
static inline uint32_t isa_trap_cause(void)
{
    uint32_t v;
    __asm__ volatile("csrr %0, mcause" : "=r"(v));
    return v;
}
static inline uintptr_t isa_trap_epc(void)
{
    uintptr_t v;
    __asm__ volatile("csrr %0, mepc" : "=r"(v));
    return v;
}
static inline uintptr_t isa_trap_info_word(void)
{
    uintptr_t v;
    __asm__ volatile("csrr %0, mtval" : "=r"(v));
    return v;
}
static inline int isa_trap_is_irq(uint32_t cause)
{
    return (int32_t)cause < 0;
}
static inline uint32_t isa_trap_code(uint32_t cause)
{
    return cause & 0xFFu;
}
