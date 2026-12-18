#pragma once
#include <stdint.h>
#include <stddef.h>

enum
{
    ISA_STACK_ALIGN = 4
};

extern void isa_ctx_switch(uint8_t *old_sp4, uintptr_t stack_base, uintptr_t new_sp);
extern void isa_proc_trampoline(void);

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
    uint32_t *frame = stack_top - 3;
    frame[0] = (uint32_t)(uintptr_t)isa_proc_trampoline;
    frame[1] = (uint32_t)(uintptr_t)entry;
    frame[2] = 0;
    return 3;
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
