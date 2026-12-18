#pragma once
#include <stdint.h>
#include <stddef.h>
#include "hal.h"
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
static inline void console_write_line(const char *s)
{
    console_write(s);
    console_newline();
}
static inline void console_write_hex(unsigned long u)
{
    char rev[16];
    int n = 0;
    if (u == 0)
    {
        hal_console_putc('0');
        return;
    }
    while (u != 0)
    {
        int d = (int)(u & 0x0F);
        rev[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        u >>= 4;
    }
    while (n > 0)
        hal_console_putc(rev[--n]);
}

size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int str_cat(char *dst, int pos, int len, const char *src);
void printk(const char *msg);
void panic(const char *msg);
void trap_handler(struct trap_frame *frame);
