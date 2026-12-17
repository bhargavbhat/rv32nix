#pragma once
#include <stdint.h>
#include <stddef.h>

enum
{
    SYS_PATH_LEN = 16,
    SYS_FD_STDIN = 0,
    SYS_FD_STDOUT = 1,
    SYS_FD_FIRST = 2,
    SYS_O_READ = 0,
    SYS_O_WRITE = 1,
    SYS_O_CREATE = 2
};

int sys_open(const char *path, int flags);
int sys_read(int fd, char *buf, int len);
int sys_write(int fd, const char *buf, int len);
int sys_close(int fd);
int sys_readdir(const char *path, int index, char *name, int name_len, int *is_dir);
int sys_chdir(const char *path);
int sys_getcwd(char *buf, int len);
int sys_spawn(void (*entry)(void));
void sys_yield(void);
void sys_exit(int status);
