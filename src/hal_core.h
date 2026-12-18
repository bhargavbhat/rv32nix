#pragma once
#include "hal.h"
#include "kctx.h"

static inline void hal_console_putc(char c)
{
    if (kctx.hal)
        kctx.hal->console_putc(c);
}
static inline int hal_console_getc(void)
{
    return kctx.hal ? kctx.hal->console_getc() : -1;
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
static inline int hal_gpio_valid(int pin)
{
    return hal_gpio_valid_pin(pin) && kctx.hal && kctx.hal->gpio_valid &&
           kctx.hal->gpio_valid(pin);
}
static inline uint32_t hal_ticks(void)
{
    return kctx.hal ? kctx.hal->ticks() : 0;
}
