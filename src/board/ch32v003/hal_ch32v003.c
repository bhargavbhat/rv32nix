#include "hal.h"
#include "kctx.h"

enum
{
    CH32_RCC_BASE = 0x40021000,
    CH32_USART1_BASE = 0x40013800,
    CH32_GPIOA_BASE = 0x40010800,
    CH32_GPIOC_BASE = 0x40011000,
    CH32_GPIOD_BASE = 0x40011400,
    CH32_RCC_APB2PCENR = 6,
    CH32_RCC_IOPAEN = 1 << 2,
    CH32_RCC_IOPCEN = 1 << 4,
    CH32_RCC_IOPDEN = 1 << 5,
    CH32_RCC_USART1EN = 1 << 14,
    CH32_GPIO_CFGLR = 0,
    CH32_GPIO_CFGHR = 1,
    CH32_GPIO_INDR = 2,
    CH32_GPIO_BSHR = 4,
    CH32_GPIO_MODE_IN_FLOATING = 4,
    CH32_GPIO_MODE_IN_PULLUPDOWN = 8,
    CH32_GPIO_MODE_OUT_PP_50MHZ = 3,
    CH32_GPIO_MODE_AF_PP_50MHZ = 11,
    CH32_GPIO_MODE_MASK = 0x0F,
    CH32_GPIO_PIN_BITS = 4,
    CH32_GPIO_PINS_PER_CFG = 8,
    CH32_GPIO_PIN_MASK = CH32_GPIO_PINS_PER_CFG - 1, // requires pow2 pins-per-config
    CH32_GPIO_BSHR_RESET_SHIFT = 16
};
static const uint32_t CH32_SYSTICK_BASE = 0xE000F000u;
static const uint32_t CH32_SYSCLK_HZ = 48000000u;
static const uint32_t CH32_UART_BAUD = 115200u;

enum
{
    CH32_USART_STATR = 0,
    CH32_USART_DATAR = 1,
    CH32_USART_BRR = 2,
    CH32_USART_CTLR1 = 3,
    CH32_USART_STATR_RXNE = 0x0020,
    CH32_USART_STATR_TXE = 0x0080,
    CH32_USART_CTLR1_RE = 0x0004,
    CH32_USART_CTLR1_TE = 0x0008,
    CH32_USART_CTLR1_UE = 0x2000,
    CH32_USART1_TX_PIN = 5,
    CH32_USART1_RX_PIN = 6,
    CH32_USART_RX_MASK = 0xFF
};

static volatile uint32_t *ch32_reg32(uint32_t base, uint32_t word_index)
{
    return (volatile uint32_t *)(uintptr_t)(base + word_index * 4u);
}
static volatile uint16_t *ch32_reg16(uint32_t base, uint32_t word_index)
{
    return (volatile uint16_t *)(uintptr_t)(base + word_index * 4u);
}

static void ch32_console_init(void)
{
    volatile uint32_t *pd_cfglr;
    *ch32_reg32(CH32_RCC_BASE, CH32_RCC_APB2PCENR) |= CH32_RCC_IOPDEN | CH32_RCC_USART1EN;
    pd_cfglr = ch32_reg32(CH32_GPIOD_BASE, CH32_GPIO_CFGLR);
    *pd_cfglr = (*pd_cfglr &
                 ~((CH32_GPIO_MODE_MASK << (CH32_USART1_TX_PIN * CH32_GPIO_PIN_BITS)) |
                   (CH32_GPIO_MODE_MASK << (CH32_USART1_RX_PIN * CH32_GPIO_PIN_BITS)))) |
                (CH32_GPIO_MODE_AF_PP_50MHZ << (CH32_USART1_TX_PIN * CH32_GPIO_PIN_BITS)) |
                (CH32_GPIO_MODE_IN_FLOATING << (CH32_USART1_RX_PIN * CH32_GPIO_PIN_BITS));
    *ch32_reg16(CH32_USART1_BASE, CH32_USART_BRR) =
        (uint16_t)((CH32_SYSCLK_HZ + CH32_UART_BAUD / 2u) / CH32_UART_BAUD);
    *ch32_reg16(CH32_USART1_BASE, CH32_USART_CTLR1) =
        CH32_USART_CTLR1_UE | CH32_USART_CTLR1_TE | CH32_USART_CTLR1_RE;
}
static void ch32_console_putc(char c)
{
    while (!(*ch32_reg16(CH32_USART1_BASE, CH32_USART_STATR) & CH32_USART_STATR_TXE))
    {
    }
    *ch32_reg16(CH32_USART1_BASE, CH32_USART_DATAR) = (uint16_t)c;
}
static int ch32_console_getc(void)
{
    if (!(*ch32_reg16(CH32_USART1_BASE, CH32_USART_STATR) & CH32_USART_STATR_RXNE))
        return -1;
    return (int)(*ch32_reg16(CH32_USART1_BASE, CH32_USART_DATAR) & CH32_USART_RX_MASK);
}

enum
{
    CH32_STK_CTLR = 0,
    CH32_STK_SR = 1,
    CH32_STK_CNT = 2,
    CH32_STK_CMP = 4,
    CH32_STK_STE = 1,
    CH32_STK_STIE = 2,
    CH32_STK_STRE = 8,
    CH32_STK_FLAG_BITS = 1,
    CH32_FLAG_STARTED = 1,
    CH32_FLAG_IRQ = 2,
    CH32_MIE_STIE = 1u << 12
};
static const uint32_t CH32_STK_PERIOD = 6000u;
static const uint32_t CH32_PFIC_BASE = 0xE000E000u;
static const uint32_t CH32_PFIC_IENR0_WORD = 0x100u / 4u;
static const uint32_t CH32_PFIC_IPRR0_WORD = 0x280u / 4u;
static const uint32_t CH32_SYSTICK_IRQN = 12u;
static const uint32_t CH32_SYSTICK_CODE = 12u;
static uint32_t ch32_tick_now(void)
{
    if ((kctx.hal_state[1] & CH32_FLAG_STARTED) == 0)
    {
        *ch32_reg32(CH32_SYSTICK_BASE, CH32_STK_CTLR) = 0;
        *ch32_reg32(CH32_SYSTICK_BASE, CH32_STK_CNT) = 0;
        *ch32_reg32(CH32_SYSTICK_BASE, CH32_STK_CMP) = CH32_STK_PERIOD - 1u;
        *ch32_reg32(CH32_SYSTICK_BASE, CH32_STK_CTLR) =
            CH32_STK_STE | CH32_STK_STRE;
        kctx.hal_state[1] |= CH32_FLAG_STARTED;
    }
    if ((kctx.hal_state[1] & CH32_FLAG_IRQ) == 0 &&
            (*ch32_reg32(CH32_SYSTICK_BASE, CH32_STK_SR) & CH32_STK_FLAG_BITS) != 0)
        kctx.hal_state[0] += CH32_STK_PERIOD;
    return kctx.hal_state[0] + *ch32_reg32(CH32_SYSTICK_BASE, CH32_STK_CNT);
}
static uint32_t ch32_ticks(void)
{
    return ch32_tick_now();
}
static void ch32_timer_enable(void)
{
    (void)ch32_tick_now();
    kctx.hal_state[1] |= CH32_FLAG_IRQ;
    *ch32_reg32(CH32_SYSTICK_BASE, CH32_STK_CTLR) =
        CH32_STK_STE | CH32_STK_STIE | CH32_STK_STRE;
    *ch32_reg32(CH32_PFIC_BASE, CH32_PFIC_IENR0_WORD) |= 1u << CH32_SYSTICK_IRQN;
    __asm__ volatile("csrs mie, %0" ::"r"(CH32_MIE_STIE));
    __asm__ volatile("csrs mstatus, 0x08");
}
static int ch32_timer_irq(uint32_t code)
{
    if (code != CH32_SYSTICK_CODE)
        return 0;
    kctx.hal_state[0] += CH32_STK_PERIOD;
    *ch32_reg32(CH32_SYSTICK_BASE, CH32_STK_SR) = 0;
    *ch32_reg32(CH32_PFIC_BASE, CH32_PFIC_IPRR0_WORD) = 1u << CH32_SYSTICK_IRQN;
    return 1;
}

struct ch32_pin
{
    uint32_t port;
    uint8_t bit;
};
static const struct ch32_pin ch32_pin_map[MAX_PINS] =
{
    {CH32_GPIOA_BASE, 1}, {CH32_GPIOA_BASE, 2},
    {CH32_GPIOC_BASE, 0}, {CH32_GPIOC_BASE, 1},
    {CH32_GPIOC_BASE, 2}, {CH32_GPIOC_BASE, 3},
    {CH32_GPIOC_BASE, 4}, {CH32_GPIOC_BASE, 5},
    {CH32_GPIOC_BASE, 6}, {CH32_GPIOC_BASE, 7},
    {CH32_GPIOD_BASE, 0}, {CH32_GPIOD_BASE, 1},
    {CH32_GPIOD_BASE, 2}, {CH32_GPIOD_BASE, 3},
    {CH32_GPIOD_BASE, 4}, {0, 0}
};

static int ch32_gpio_valid(int pin)
{
    return hal_gpio_valid_pin(pin) && ch32_pin_map[pin].port != 0;
}
static void ch32_gpio_configure(int pin, int mode)
{
    const struct ch32_pin *p = &ch32_pin_map[pin];
    volatile uint32_t *cfg;
    uint32_t shift = (uint32_t)(p->bit & CH32_GPIO_PIN_MASK) * CH32_GPIO_PIN_BITS;
    uint32_t nibble;
    if (!ch32_gpio_valid(pin))
        return;
    *ch32_reg32(CH32_RCC_BASE, CH32_RCC_APB2PCENR) |=
        CH32_RCC_IOPAEN | CH32_RCC_IOPCEN | CH32_RCC_IOPDEN;
    cfg = ch32_reg32(p->port, p->bit < CH32_GPIO_PINS_PER_CFG
                     ? CH32_GPIO_CFGLR : CH32_GPIO_CFGHR);
    if (mode == GPIO_OUTPUT)
    {
        nibble = CH32_GPIO_MODE_OUT_PP_50MHZ;
    }
    else if (mode == GPIO_INPUT_PULLUP)
    {
        nibble = CH32_GPIO_MODE_IN_PULLUPDOWN;
        *ch32_reg32(p->port, CH32_GPIO_BSHR) = 1u << p->bit;
    }
    else
    {
        nibble = CH32_GPIO_MODE_IN_FLOATING;
    }
    *cfg = (*cfg & ~(CH32_GPIO_MODE_MASK << shift)) | (nibble << shift);
}
static void ch32_gpio_write(int pin, int value)
{
    const struct ch32_pin *p = &ch32_pin_map[pin];
    if (!ch32_gpio_valid(pin))
        return;
    *ch32_reg32(p->port, CH32_GPIO_BSHR) =
        value ? (1u << p->bit) : (1u << (CH32_GPIO_BSHR_RESET_SHIFT + p->bit));
}
static int ch32_gpio_read(int pin)
{
    const struct ch32_pin *p = &ch32_pin_map[pin];
    if (!ch32_gpio_valid(pin))
        return GPIO_LOW;
    return (int)((*ch32_reg32(p->port, CH32_GPIO_INDR) >> p->bit) & 1u);
}

const struct hal_ops hal_ops =
{
    .console_init = ch32_console_init,
    .console_putc = ch32_console_putc,
    .console_getc = ch32_console_getc,
    .ticks = ch32_ticks,
    .quantum_ticks = HAL_QUANTUM_MS * 6000u,
    .timer_enable = ch32_timer_enable,
    .timer_irq = ch32_timer_irq,
    .gpio_configure = ch32_gpio_configure,
    .gpio_write = ch32_gpio_write,
    .gpio_read = ch32_gpio_read,
    .gpio_valid = ch32_gpio_valid
};
