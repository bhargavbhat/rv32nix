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
    void (*timer_enable)(void);
    int (*timer_irq)(uint32_t code);
    void (*gpio_configure)(int pin, int mode);
    void (*gpio_write)(int pin, int value);
    int (*gpio_read)(int pin);
    int (*gpio_valid)(int pin);
    uint32_t (*time_ms)(void);
};

void hal_trap_halt(void);
void hal_panic(void);

extern const struct hal_ops hal_ops;

void hal_init(void);

static inline int hal_gpio_valid_pin(int pin)
{
    return pin >= 0 && pin < MAX_PINS;
}
