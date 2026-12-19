#pragma once
#include <stdint.h>
#include <stddef.h>

enum
{
    ENOENT = 2,
    ESRCH = 3,
    EIO = 5,
    EBADF = 9,
    EFAULT = 14,
    EBUSY = 16,
    EEXIST = 17,
    ENODEV = 19,
    ENOTDIR = 20,
    EINVAL = 22,
    ENOSPC = 28,
    ENAMETOOLONG = 36
};

enum
{
    SYS_PATH_LEN = 16,
    SYS_FD_STDIN = 0,
    SYS_FD_STDOUT = 1,
    SYS_FD_FIRST = 2,
    SYS_O_READ = 0,
    SYS_O_WRITE = 1,
    SYS_O_CREATE = 2,
    SYS_O_TRUNC = 4,
    SYS_O_APPEND = 8
};

enum
{
    SYS_REDIRECT_CONSOLE = 0,
    SYS_REDIRECT_PIPE = 1,
    SYS_REDIRECT_QUERY = 2
};

enum
{
    SYS_SEEK_SET = 0,
    SYS_SEEK_CUR = 1,
    SYS_SEEK_END = 2
};

enum
{
    SIGHUP = 0,
    SIGINT = 1,
    SIGQUIT = 2,
    SIGKILL = 3,
    SIGTERM = 4,
    SIGTSTP = 5,
    SIGCONT = 6,
    SIGCHLD = 7
};

int sys_open(const char *path, int flags);
int sys_read(int fd, char *buf, int len);
int sys_write(int fd, const char *buf, int len);
int sys_close(int fd);
int sys_lseek(int fd, int offset, int whence);
int sys_redirect(int fd, int kind);
int sys_remove(const char *path);
int sys_rename(const char *oldpath, const char *newpath);
struct sys_stat
{
    uint16_t size;
    uint8_t is_dir;
};

int sys_stat(const char *path, struct sys_stat *st);
int sys_ps_line(int index, char *buf, int len);

int sys_readdir(const char *path, int index, char *name, int name_len, int *is_dir);
int sys_chdir(const char *path);
int sys_getcwd(char *buf, int len);
int sys_spawn(void (*entry)(void));
int sys_kill(int pid, int sig);
int sys_wait(int pid);
void sys_yield(void);
void sys_exit(int status);
