#pragma once
#include <stdint.h>
#include <stddef.h>

static const uint32_t HAL_QUANTUM_MS = 1u;

enum { MAX_PINS = 16 };
enum { GPIO_LOW = 0, GPIO_HIGH = 1 };
enum { GPIO_INPUT = 0, GPIO_OUTPUT = 1, GPIO_INPUT_PULLUP = 2 };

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
    int (*gpio_valid)(int pin);
};

extern const struct hal_ops hal_ops;

void hal_init(void);

static inline int hal_gpio_valid_pin(int pin)
{
    return pin >= 0 && pin < MAX_PINS;
}
