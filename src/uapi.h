#pragma once

#include "userland.h"

int ulen(const char *s);
int scmp(const char *a, const char *b);
char *u_arg(int index);
void u_error(int rc);
int udec(int v, char *buf);
int uout_write(const char *buf, int len);
int u_read_byte(int fd, char *ch);
int uputs(const char *s);
int unewline(void);
void uspace(void);
void put_u16(int v);
int u_copy_paths(const char *inpath, const char *outpath);
int bg_state(void);
void bg_reap(void);
