#pragma once
#include <stdint.h>
#include <stddef.h>
#include "hal_core.h"
#include "syscall.h"

static inline void console_write(const char *s)
{
    while (*s != '\0')
    {
        hal_console_putc(*s);
        s++;
    }
}
static inline void console_newline(void)
{
    hal_console_putc('\r');
    hal_console_putc('\n');
}
static inline void console_write_hex(uint32_t u)
{
    if (u == 0)
    {
        hal_console_putc('0');
        return;
    }
    while ((u & 0xF0000000u) == 0)
        u <<= 4;
    do
    {
        uint32_t d = u >> 28;
        hal_console_putc((char)(d < 10u ? '0' + d : 'a' + d - 10u));
        u <<= 4;
    }
    while (u != 0);
}

size_t strlen(const char *s);
int str_cat(char *dst, int pos, int len, const char *src);
void panic(void);
struct trap_frame;
void trap_handler(struct trap_frame *frame);
