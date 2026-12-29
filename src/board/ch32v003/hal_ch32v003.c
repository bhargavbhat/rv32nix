#include "hal.h"
#include "kctx.h"
#include "rv32ftl.h"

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
    CH32_GPIO_PIN_MASK = CH32_GPIO_PINS_PER_CFG - 1,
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
    *ch32_reg32(CH32_RCC_BASE, CH32_RCC_APB2PCENR) |=
        CH32_RCC_IOPAEN | CH32_RCC_IOPCEN | CH32_RCC_IOPDEN | CH32_RCC_USART1EN;
    pd_cfglr = ch32_reg32(CH32_GPIOD_BASE, CH32_GPIO_CFGLR);
    *pd_cfglr = (*pd_cfglr &
                 ~(((uint32_t)CH32_GPIO_MODE_MASK << (CH32_USART1_TX_PIN * CH32_GPIO_PIN_BITS)) |
                   ((uint32_t)CH32_GPIO_MODE_MASK << (CH32_USART1_RX_PIN * CH32_GPIO_PIN_BITS)))) |
                ((uint32_t)CH32_GPIO_MODE_AF_PP_50MHZ << (CH32_USART1_TX_PIN * CH32_GPIO_PIN_BITS)) |
                ((uint32_t)CH32_GPIO_MODE_IN_FLOATING << (CH32_USART1_RX_PIN * CH32_GPIO_PIN_BITS));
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

static uint32_t ch32_pin_loc(int pin)
{
    uint32_t port;
    uint32_t bit;
    if (pin < 0 || pin >= 15)
        return 0;
    if (pin < 2)
    {
        port = CH32_GPIOA_BASE;
        bit = (uint32_t)pin + 1u;
    }
    else if (pin < 10)
    {
        port = CH32_GPIOC_BASE;
        bit = (uint32_t)pin - 2u;
    }
    else
    {
        port = CH32_GPIOD_BASE;
        bit = (uint32_t)pin - 10u;
    }
    return port + bit;
}

static int ch32_gpio_valid(int pin)
{
    return hal_gpio_valid_pin(pin) && pin < 15;
}
static void ch32_gpio_configure(int pin, int mode)
{
    uint32_t loc = ch32_pin_loc(pin);
    uint32_t bit;
    volatile uint32_t *cfg;
    uint32_t shift;
    uint32_t nibble;
    if (loc == 0)
        return;
    bit = loc & 0xFFu;
    shift = (bit & CH32_GPIO_PIN_MASK) * CH32_GPIO_PIN_BITS;
    cfg = ch32_reg32(loc & ~0xFFu, bit < CH32_GPIO_PINS_PER_CFG
                     ? CH32_GPIO_CFGLR : CH32_GPIO_CFGHR);
    if (mode == GPIO_OUTPUT)
    {
        nibble = CH32_GPIO_MODE_OUT_PP_50MHZ;
    }
    else if (mode == GPIO_INPUT_PULLUP)
    {
        nibble = CH32_GPIO_MODE_IN_PULLUPDOWN;
        *ch32_reg32(loc & ~0xFFu, CH32_GPIO_BSHR) = 1u << bit;
    }
    else
    {
        nibble = CH32_GPIO_MODE_IN_FLOATING;
    }
    *cfg = (*cfg & ~((uint32_t)CH32_GPIO_MODE_MASK << shift)) | (nibble << shift);
}
static void ch32_gpio_write(int pin, int value)
{
    uint32_t loc = ch32_pin_loc(pin);
    uint32_t bit;
    if (loc == 0)
        return;
    bit = loc & 0xFFu;
    *ch32_reg32(loc & ~0xFFu, CH32_GPIO_BSHR) =
        value ? (1u << bit) : (1u << (CH32_GPIO_BSHR_RESET_SHIFT + bit));
}
static int ch32_gpio_read(int pin)
{
    uint32_t loc = ch32_pin_loc(pin);
    if (loc == 0)
        return GPIO_LOW;
    return (int)((*ch32_reg32(loc & ~0xFFu, CH32_GPIO_INDR) >> (loc & 0xFFu)) & 1u);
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

enum
{
    CH32_FLASH_BASE = 0x40022000,
    CH32_FLASH_KEYR = 1,
    CH32_FLASH_STATR = 3,
    CH32_FLASH_CTLR = 4,
    CH32_FLASH_ADDR = 5,
    CH32_FLASH_MODEKEYR = 9,
    CH32_FLASH_LOCK_BITS = (1u << 7) | (1u << 15),
    CH32_FLASH_PAGE_ER = (1u << 17),
    CH32_FLASH_PG = 1u,
    CH32_FLASH_STRT = (1u << 6),
    CH32_FLASH_BSY = 1u,
    CH32_FLASH_STORAGE_BASE = 0x00003800
};

static const uint32_t CH32_FLASH_KEY1 = 0x45670123u;
static const uint32_t CH32_FLASH_KEY2 = 0xCDEF89ABu;

extern char _storage_start;
extern char _sd_start;

static volatile uint32_t *ch32_flash_word(uint32_t index)
{
    return (volatile uint32_t *)(uintptr_t)(CH32_FLASH_BASE + index * 4u);
}

static __attribute__((always_inline)) inline void ch32_flash_wait(void)
{
    while ((*ch32_flash_word(CH32_FLASH_STATR) & CH32_FLASH_BSY) != 0)
    {
    }
}

static __attribute__((always_inline)) inline void ch32_flash_unlock(void)
{
    *ch32_flash_word(CH32_FLASH_KEYR) = CH32_FLASH_KEY1;
    *ch32_flash_word(CH32_FLASH_KEYR) = CH32_FLASH_KEY2;
    *ch32_flash_word(CH32_FLASH_MODEKEYR) = CH32_FLASH_KEY1;
    *ch32_flash_word(CH32_FLASH_MODEKEYR) = CH32_FLASH_KEY2;
}

static __attribute__((noinline)) void ch32_flash_start(void)
{
    ch32_flash_unlock();
    ch32_flash_wait();
}

static __attribute__((noinline)) void ch32_flash_end(uint32_t bit)
{
    ch32_flash_wait();
    *ch32_flash_word(CH32_FLASH_CTLR) =
        (*ch32_flash_word(CH32_FLASH_CTLR) & ~bit) | CH32_FLASH_LOCK_BITS;
}

static uint32_t ch32_storage_addr(const void *context, uint32_t offset)
{
    return (uint32_t)(uintptr_t)context + offset;
}

static int ch32_storage_read16(const void *context, uint32_t offset, uint16_t *value)
{
    *value = *(volatile uint16_t *)(uintptr_t)ch32_storage_addr(context, offset);
    return RV32FTL_OK;
}

static __attribute__((noinline, noipa)) uint32_t ch32_flash_target(
    const void *context, uint32_t offset, uint32_t len)
{
    if (((uintptr_t)context & ~(uintptr_t)0x400u) !=
            (uintptr_t)&_sd_start)
        return 0;
    if (len > 1024u || offset >= 1024u || (offset & (len - 1u)) != 0)
        return 0;
    return (uint32_t)((uintptr_t)context + offset);
}

static int ch32_storage_program16(const void *context, uint32_t offset, uint16_t value)
{
    uint32_t addr = ch32_flash_target(context, offset, 2u);
    if (addr == 0)
        return RV32FTL_ERR_RANGE;
    ch32_flash_start();
    *ch32_flash_word(CH32_FLASH_CTLR) |= CH32_FLASH_PG;
    *(volatile uint16_t *)(uintptr_t)addr = value;
    ch32_flash_end(CH32_FLASH_PG);
    return RV32FTL_OK;
}

static int ch32_storage_erase(const void *context, uint32_t erase_index)
{
    uint32_t addr;
    if (erase_index >= 16u)
        return RV32FTL_ERR_RANGE;
    addr = ch32_flash_target(context, erase_index << 6, 64u);
    if (addr == 0)
        return RV32FTL_ERR_RANGE;
    ch32_flash_start();
    *ch32_flash_word(CH32_FLASH_CTLR) |= CH32_FLASH_PAGE_ER;
    *ch32_flash_word(CH32_FLASH_ADDR) = addr;
    *ch32_flash_word(CH32_FLASH_CTLR) |= CH32_FLASH_STRT;
    ch32_flash_end(CH32_FLASH_PAGE_ER);
    return RV32FTL_OK;
}

const struct rv32ftl_media rv32fs_media =
{
    .volume_bytes = 1024u,
    .record_size = 64u,
    .program_unit = 2u,
    .record_shift = 6u,
    .erased_byte = 0xFFu,
    .rww = RV32FTL_RWW_NONE,
    .context = &_storage_start,
    .init = 0,
    .read16 = ch32_storage_read16,
    .program16 = ch32_storage_program16,
    .erase_block = ch32_storage_erase,
};

const struct rv32ftl_media rv32sd_media =
{
    .volume_bytes = 1024u,
    .record_size = 64u,
    .program_unit = 2u,
    .record_shift = 6u,
    .erased_byte = 0xFFu,
    .rww = RV32FTL_RWW_NONE,
    .context = &_sd_start,
    .init = 0,
    .read16 = ch32_storage_read16,
    .program16 = ch32_storage_program16,
    .erase_block = ch32_storage_erase,
};
