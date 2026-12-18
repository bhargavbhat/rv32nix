#pragma once
#include <stdint.h>
#include <stddef.h>

enum hal_platform
{
    HAL_PLATFORM_QEMU_VIRT = 0,
    HAL_PLATFORM_CH32V003 = 1
};
static const int HAL_PLATFORM = HAL_PLATFORM_QEMU_VIRT;

static const uint32_t HAL_CH32_SYSCLK_HZ = 48000000u;
static const uint32_t HAL_CH32_UART_BAUD = 115200u;
static const uint32_t HAL_QUANTUM_MS = 1u;

enum { MAX_PINS = 16 };
enum { GPIO_LOW = 0, GPIO_HIGH = 1 };
enum { GPIO_INPUT = 0, GPIO_OUTPUT = 1, GPIO_INPUT_PULLUP = 2 };

struct trap_frame
{
    uint32_t x[16];
};

static inline uint32_t csr_read_mcycle(void)
{
    uint32_t v;
    __asm__ volatile("csrr %0, mcycle" : "=r"(v));
    return v;
}
static inline uint32_t csr_read_mcause(void)
{
    uint32_t v;
    __asm__ volatile("csrr %0, mcause" : "=r"(v));
    return v;
}
static inline uint32_t csr_read_mtval(void)
{
    uint32_t v;
    __asm__ volatile("csrr %0, mtval" : "=r"(v));
    return v;
}
static inline uint32_t csr_read_mepc(void)
{
    uint32_t v;
    __asm__ volatile("csrr %0, mepc" : "=r"(v));
    return v;
}

struct hal_ops
{
    void (*console_init)(void);
    void (*console_putc)(char c);
    int (*console_getc)(void);
    uint32_t (*ticks)(void);
    uint32_t quantum_ticks;
    void (*timer_enable)(void);
    int (*timer_irq)(uint32_t code);
    void (*gpio_configure)(int pin, int mode);
    void (*gpio_write)(int pin, int value);
    int (*gpio_read)(int pin);
};

#include "kctx.h"

extern const struct hal_ops hal_ops_qemu_virt;
extern const struct hal_ops hal_ops_ch32v003;

void hal_init(void);

static inline void hal_console_putc(char c)
{
    if (kctx.hal)
        kctx.hal->console_putc(c);
}
static inline int hal_console_getc(void)
{
    return kctx.hal ? kctx.hal->console_getc() : -1;
}
static inline int hal_gpio_valid_pin(int pin)
{
    return pin >= 0 && pin < MAX_PINS;
}
static inline void hal_gpio_configure(int pin, int mode)
{
    if (hal_gpio_valid_pin(pin) && kctx.hal)
        kctx.hal->gpio_configure(pin, mode);
}
static inline void hal_gpio_write(int pin, int value)
{
    if (hal_gpio_valid_pin(pin) && kctx.hal)
        kctx.hal->gpio_write(pin, value);
}
static inline int hal_gpio_read(int pin)
{
    return (hal_gpio_valid_pin(pin) && kctx.hal) ? kctx.hal->gpio_read(pin) : GPIO_LOW;
}
static inline uint32_t hal_ticks(void)
{
    return kctx.hal ? kctx.hal->ticks() : 0;
}
