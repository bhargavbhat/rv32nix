#pragma once
#include <stdint.h>
#include <stddef.h>
#include "hal.h"

enum
{
    ENOENT = 2,
    EBADF = 9,
    EEXIST = 17,
    ENODEV = 19,
    EINVAL = 22,
    ENOSPC = 28,
    ENAMETOOLONG = 36
};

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
static inline void console_write_num(unsigned long u)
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
        rev[n++] = (char)('0' + (int)(u % 10ul));
        u /= 10ul;
    }
    while (n > 0)
        hal_console_putc(rev[--n]);
}

size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
void printk(const char *msg);
void trap_handler(struct trap_frame *frame);
