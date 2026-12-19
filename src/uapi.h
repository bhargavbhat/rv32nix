#pragma once

#include "userland.h"

enum u_diag
{
    U_DIAG_NOT_FOUND = 0,
    U_DIAG_NOT_AVAILABLE,
    U_DIAG_BUSY,
    U_DIAG_EXISTS,
    U_DIAG_INVALID_OP
};

static __attribute__((always_inline)) inline int ulen(const char *s)
{
    int n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}

int scmp(const char *a, const char *b);
char *u_arg(int index);
const char *u_after(const char *s, const char *prefix);
void u_error(enum u_diag diag);
void uusage(const char *cmd);
int uin_read(char *buf, int len);
int uout_write(const char *buf, int len);
int u_read_byte(int fd, char *ch);
void uputs(const char *s);
int unewline(void);
void uspace(void);
void put_u16(int v);
int atoi_small(const char *s);
int u_parse_range(int argc, char *mode, uint16_t *count, int *start);
int u_copy_paths(const char *inpath, const char *outpath, int limit);
