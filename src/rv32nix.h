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
    int shift = 28;
    if (u == 0)
    {
        hal_console_putc('0');
        return;
    }
    while (shift > 0 && ((u >> shift) & 0x0Fu) == 0)
        shift -= 4;
    while (shift >= 0)
    {
        uint32_t d = (u >> shift) & 0x0Fu;
        hal_console_putc((char)(d < 10u ? '0' + d : 'a' + d - 10u));
        shift -= 4;
    }
}

size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int str_cat(char *dst, int pos, int len, const char *src);
void panic(const char *msg);
void trap_handler(void);
