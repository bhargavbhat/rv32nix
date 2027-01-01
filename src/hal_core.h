#pragma once
#include "hal.h"
#include "kctx.h"

static inline void hal_console_putc(char c)
{
    hal_ops.console_putc(c);
}
static inline int hal_console_getc(void)
{
    return hal_ops.console_getc();
}
static inline uint32_t hal_time_ms(void)
{
    return hal_ops.time_ms();
}
static inline void hal_gpio_configure(int pin, int mode)
{
    if (hal_gpio_valid_pin(pin))
        hal_ops.gpio_configure(pin, mode);
}
static inline void hal_gpio_write(int pin, int value)
{
    if (hal_gpio_valid_pin(pin))
        hal_ops.gpio_write(pin, value);
}
static inline int hal_gpio_read(int pin)
{
    return hal_gpio_valid_pin(pin) ? hal_ops.gpio_read(pin) : GPIO_LOW;
}
static inline int hal_gpio_valid(int pin)
{
    return hal_gpio_valid_pin(pin) && hal_ops.gpio_valid &&
           hal_ops.gpio_valid(pin);
}
