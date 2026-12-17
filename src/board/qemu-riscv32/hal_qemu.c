#include "hal.h"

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

static const uint32_t QEMU_MCYCLES_PER_SEC = 2200000000u;
static const uint32_t QEMU_MCYCLES_PER_MS = QEMU_MCYCLES_PER_SEC / 1000u;
static uint32_t qemu_cycle_last;
static uint32_t qemu_cycle_rem;
static uint32_t qemu_uptime_counter;
static int qemu_cycle_started;

static uint32_t qemu_ticks(void)
{
    return csr_read_mcycle();
}
static unsigned long qemu_uptime_ms(void)
{
    uint32_t now = csr_read_mcycle();
    if (!qemu_cycle_started)
    {
        qemu_cycle_started = 1;
        qemu_cycle_last = now;
        return 0;
    }
    qemu_cycle_rem += now - qemu_cycle_last;
    qemu_cycle_last = now;
    if (qemu_cycle_rem >= QEMU_MCYCLES_PER_MS)
    {
        qemu_uptime_counter += qemu_cycle_rem / QEMU_MCYCLES_PER_MS;
        qemu_cycle_rem %= QEMU_MCYCLES_PER_MS;
    }
    return (unsigned long)qemu_uptime_counter;
}

static const uint32_t QEMU_GPIO_BASE = 0x12000000u;
static const uint32_t QEMU_GPIO_BYTES = 16u;
static const uint32_t QEMU_GPIO_WINDOW_BYTES = MAX_PINS * 16u;
static uint32_t qemu_gpio_store[MAX_PINS * 4];

static volatile uint32_t *qemu_gpio_regs(int pin)
{
    return (volatile uint32_t *)(uintptr_t)(QEMU_GPIO_BASE + (uint32_t)pin * QEMU_GPIO_BYTES);
}
static void qemu_gpio_configure(int pin, int mode)
{
    volatile uint32_t *r = qemu_gpio_regs(pin);
    r[0] = (uint32_t)mode;
    if (mode == GPIO_INPUT_PULLUP)
        r[2] = (uint32_t)GPIO_HIGH;
}
static void qemu_gpio_write(int pin, int value)
{
    qemu_gpio_regs(pin)[1] = value ? (uint32_t)GPIO_HIGH : (uint32_t)GPIO_LOW;
}
static int qemu_gpio_read(int pin)
{
    volatile uint32_t *r = qemu_gpio_regs(pin);
    return (int)r[r[0] == (uint32_t)GPIO_OUTPUT ? 1 : 2];
}

static uint32_t qemu_sign_extend(uint32_t value, int bits)
{
    uint32_t sign_bit = 1u << (bits - 1);
    return (value & sign_bit) ? value | (~0u << bits) : value;
}

static int qemu_emulate_mmio(struct trap_frame *frame, uint32_t cause,
                             uint32_t mepc, uint32_t mtval)
{
    uint32_t insn = *(volatile uint32_t *)(uintptr_t)mepc;
    uint32_t opcode = insn & 0x7Fu;
    uint32_t funct3 = (insn >> 12) & 0x7u;
    (void)mtval;
    if (cause != 5 && cause != 7)
        return 0;
    if (funct3 != 2u)
        return 0;
    if (opcode == 0x03u)
    {
        uint32_t rs1 = (insn >> 15) & 0x1Fu;
        uint32_t rd = (insn >> 7) & 0x1Fu;
        uint32_t addr, offset;
        if (rs1 > 15 || rd > 15)
            return 0;
        addr = frame->x[rs1] + qemu_sign_extend(insn >> 20, 12);
        offset = addr - QEMU_GPIO_BASE;
        if (addr < QEMU_GPIO_BASE || offset >= QEMU_GPIO_WINDOW_BYTES || (offset & 3u) != 0)
            return 0;
        if (rd != 0)
            frame->x[rd] = qemu_gpio_store[offset >> 2];
    }
    else if (opcode == 0x23u)
    {
        uint32_t rs1 = (insn >> 15) & 0x1Fu;
        uint32_t rs2 = (insn >> 20) & 0x1Fu;
        uint32_t imm = ((insn >> 25) << 5) | ((insn >> 7) & 0x1Fu);
        uint32_t addr, offset;
        if (rs1 > 15 || rs2 > 15)
            return 0;
        addr = frame->x[rs1] + qemu_sign_extend(imm, 12);
        offset = addr - QEMU_GPIO_BASE;
        if (addr < QEMU_GPIO_BASE || offset >= QEMU_GPIO_WINDOW_BYTES || (offset & 3u) != 0)
            return 0;
        qemu_gpio_store[offset >> 2] = frame->x[rs2];
    }
    else
    {
        return 0;
    }
    csr_write_mepc(mepc + 4u);
    return 1;
}

const struct hal_ops hal_ops_qemu_virt =
{
    qemu_console_init,
    qemu_console_putc,
    qemu_console_getc,
    qemu_uptime_ms,
    qemu_ticks,
    qemu_gpio_configure,
    qemu_gpio_write,
    qemu_gpio_read,
    qemu_emulate_mmio
};
