#include "hal.h"
#include "kctx.h"
#include "isa.h"
#include "rv32ftl.h"
#include "rv32nix.h"

static const uint32_t QEMU_UART_BASE = 0x10000000u;
static volatile uint8_t *qemu_uart_reg(uint32_t offset)
{
    return (volatile uint8_t *)(uintptr_t)(QEMU_UART_BASE + offset);
}
static void qemu_console_init(void)
{
    *qemu_uart_reg(1) = 0x00;
    *qemu_uart_reg(3) = 0x83;
    *qemu_uart_reg(0) = 0x02;
    *qemu_uart_reg(1) = 0x00;
    *qemu_uart_reg(3) = 0x03;
    *qemu_uart_reg(2) = 0x07;
    *qemu_uart_reg(4) = 0x00;
}
static void qemu_console_putc(char c)
{
    while (!(*qemu_uart_reg(5) & 0x20))
    {
    }
    *qemu_uart_reg(0) = (uint8_t)c;
}
static int qemu_console_getc(void)
{
    if (!(*qemu_uart_reg(5) & 0x01))
        return -1;
    return *qemu_uart_reg(0);
}



static const uint32_t QEMU_CLINT_BASE = 0x02000000u;
static const uint32_t QEMU_CLINT_MTIMECMP_WORD = 0x4000u / 4u;
static const uint32_t QEMU_CLINT_MTIME_WORD = 0xBFF8u / 4u;
static const uint32_t QEMU_CLINT_TICKS_PER_MS = 10000u;

static void qemu_timer_rearm(void)
{
    volatile uint32_t *clint = (volatile uint32_t *)(uintptr_t)QEMU_CLINT_BASE;
    uint32_t lo = clint[QEMU_CLINT_MTIME_WORD];
    uint32_t hi = clint[QEMU_CLINT_MTIME_WORD + 1];
    uint32_t cmp_lo = lo + QEMU_CLINT_TICKS_PER_MS * HAL_QUANTUM_MS;
    uint32_t cmp_hi = hi + (cmp_lo < lo ? 1u : 0u);
    clint[QEMU_CLINT_MTIMECMP_WORD] = cmp_lo;
    clint[QEMU_CLINT_MTIMECMP_WORD + 1] = cmp_hi;
}
enum
{
    QEMU_MIE_MTIE = 1u << 7
};

static void qemu_timer_enable(void)
{
    qemu_timer_rearm();
    __asm__ volatile("csrs mie, %0" ::"r"(QEMU_MIE_MTIE));
    __asm__ volatile("csrs mstatus, 0x08");
}
static int qemu_timer_irq(uint32_t code)
{
    if (code != 7u)
        return 0;
    qemu_timer_rearm();
    return 1;
}

static uint8_t *qemu_gpio_store(void)
{
    return (uint8_t *)kctx.hal_state;
}

static uint8_t qemu_gpio_get(int pin)
{
    uint8_t byte = qemu_gpio_store()[pin >> 1];
    return (uint8_t)((pin & 1) != 0 ? (byte >> 4) : (byte & 0x0Fu));
}

static void qemu_gpio_put(int pin, uint8_t flags)
{
    uint8_t *store = qemu_gpio_store();
    int index = pin >> 1;
    uint8_t byte = store[index];
    if ((pin & 1) != 0)
        byte = (uint8_t)((byte & 0x0Fu) | (flags << 4));
    else
        byte = (uint8_t)((byte & 0xF0u) | (flags & 0x0Fu));
    store[index] = byte;
}

static void qemu_gpio_configure(int pin, int mode)
{
    uint8_t flags = (uint8_t)(qemu_gpio_get(pin) & 0x0Cu);
    if (mode == GPIO_INPUT_PULLUP)
        flags = (uint8_t)(flags | 0x08u);
    qemu_gpio_put(pin, (uint8_t)(flags | (uint8_t)mode));
}
static void qemu_gpio_write(int pin, int value)
{
    uint8_t flags = qemu_gpio_get(pin);
    qemu_gpio_put(pin, (uint8_t)((flags & ~0x04u) | (value ? 0x04u : 0u)));
}
static int qemu_gpio_read(int pin)
{
    uint8_t flags = qemu_gpio_get(pin);
    return (int)((flags >> ((flags & 0x03u) == (uint8_t)GPIO_OUTPUT ? 2 : 3)) & 1u);
}
static int qemu_gpio_valid(int pin)
{
    return hal_gpio_valid_pin(pin);
}

void hal_panic(void)
{
    console_write("E005\r\n");
}

void hal_trap_halt(void)
{
    console_write("T:");
    console_write_hex(isa_trap_cause());
    console_write(" ");
    console_write_hex((uint32_t)isa_trap_epc());
    console_write(" ");
    console_write_hex((uint32_t)isa_trap_info_word());
    console_newline();
}

const struct hal_ops hal_ops =
{
    .console_init = qemu_console_init,
    .console_putc = qemu_console_putc,
    .console_getc = qemu_console_getc,
    .timer_enable = qemu_timer_enable,
    .timer_irq = qemu_timer_irq,
    .gpio_configure = qemu_gpio_configure,
    .gpio_write = qemu_gpio_write,
    .gpio_read = qemu_gpio_read,
    .gpio_valid = qemu_gpio_valid
};

extern char _storage_start;
extern char _sd_start;

static uint8_t *qemu_media_bytes(const void *context)
{
    return (uint8_t *)(uintptr_t)context;
}

__attribute__((noinline)) static int qemu_media_init(const void *context, uint32_t size)
{
    uint32_t i;
    uint8_t *p = qemu_media_bytes(context);
    for (i = 0; i < size; i++)
        p[i] = 0xFFu;
    return RV32FTL_OK;
}

static int qemu_storage_init(const void *context)
{
    return qemu_media_init(context, 1024u);
}

static int qemu_sd_init(const void *context)
{
    return qemu_media_init(context, 4096u);
}

static int qemu_storage_read16(const void *context, uint32_t offset, uint16_t *value)
{
    uint8_t *p = qemu_media_bytes(context);
    *value = (uint16_t)p[offset] | ((uint16_t)p[offset + 1u] << 8);
    return RV32FTL_OK;
}

static int qemu_storage_program16(const void *context, uint32_t offset, uint16_t value)
{
    uint8_t *p = qemu_media_bytes(context);
    p[offset] = (uint8_t)(value & 0xFFu);
    p[offset + 1u] = (uint8_t)((value >> 8) & 0xFFu);
    return RV32FTL_OK;
}

static int qemu_storage_erase(const void *context, uint32_t erase_index)
{
    uint32_t i;
    uint8_t *p = qemu_media_bytes(context);
    uint32_t offset = erase_index << 6;
    for (i = 0; i < 64u; i++)
        p[offset + i] = 0xFFu;
    return RV32FTL_OK;
}

const struct rv32ftl_media rv32fs_media =
{
    .volume_bytes = 1024u,
    .record_size = RV32FS_RECORD_BYTES,
    .program_unit = RV32FTL_PROGRAM_UNIT,
    .record_shift = RV32FS_RECORD_SHIFT,
    .erased_byte = RV32FTL_ERASED_BYTE,
    .rww = RV32FTL_RWW_SAFE,
    .context = &_storage_start,
    .init = qemu_storage_init,
    .read16 = qemu_storage_read16,
    .program16 = qemu_storage_program16,
    .erase_block = qemu_storage_erase,
};

const struct rv32ftl_media rv32sd_media =
{
    .volume_bytes = 4096u,
    .record_size = RV32FS_RECORD_BYTES,
    .program_unit = RV32FTL_PROGRAM_UNIT,
    .record_shift = RV32FS_RECORD_SHIFT,
    .erased_byte = RV32FTL_ERASED_BYTE,
    .rww = RV32FTL_RWW_SAFE,
    .context = &_sd_start,
    .init = qemu_sd_init,
    .read16 = qemu_storage_read16,
    .program16 = qemu_storage_program16,
    .erase_block = qemu_storage_erase,
};
