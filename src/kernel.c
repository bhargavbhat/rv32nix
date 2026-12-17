#include "rv32nix.h"
#include "filesystem.h"
#include "userland.h"
#include "process.h"
#include "syscall.h"

size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}
int strcmp(const char *a, const char *b)
{
    const unsigned char *ua = (const unsigned char *)a;
    const unsigned char *ub = (const unsigned char *)b;
    while (*ua != '\0' && *ua == *ub)
    {
        ua++;
        ub++;
    }
    return *ua - *ub;
}

void printk(const char *msg)
{
    console_write("[");
    console_write_num(hal_uptime_ms() / 1000);
    console_write("] ");
    console_write_line(msg);
}

static void trap_print_hex(uint32_t v)
{
    int shift;
    console_write("0x");
    for (shift = 28; shift >= 0; shift -= 4)
    {
        int digit = (int)((v >> shift) & 0xFu);
        hal_console_putc(digit < 10 ? (char)('0' + digit) : (char)('a' + digit - 10));
    }
}

static void trap_halt(uint32_t cause, uint32_t mepc, uint32_t mtval)
{
    console_write("TRAP cause=");
    console_write_num(cause);
    console_write(" mepc=");
    trap_print_hex(mepc);
    console_write(" mtval=");
    trap_print_hex(mtval);
    console_write_line(" - halting");
    for (;;)
    {
    }
}

void trap_handler(struct trap_frame *frame)
{
    uint32_t cause = csr_read_mcause();
    uint32_t mepc = csr_read_mepc();
    uint32_t mtval = csr_read_mtval();
    if (hal && hal->emulate_mmio && hal->emulate_mmio(frame, cause, mepc, mtval))
        return;
    trap_halt(cause, mepc, mtval);
}

static int sys_path_lookup(const char *path, enum fs_node_type type)
{
    char dir[SYS_PATH_LEN], name[FS_NAME_LEN];
    size_t len, i, split;
    if (path == 0 || path[0] == '\0')
        return -EINVAL;
    if (path[0] != '/')
    {
        fs_dir_name(proc_current()->cwd_inum, dir, sizeof(dir));
        return fs_find(dir, path, type);
    }
    len = strlen(path);
    if (len >= SYS_PATH_LEN)
        return -ENAMETOOLONG;
    while (len > 1 && path[len - 1] == '/')
        len--;
    if (len == 1)
        return (type == FS_ANY || type == FS_DIR) ? FS_ROOT_INUM : -EINVAL;
    split = len;
    while (split > 0 && path[split - 1] != '/')
        split--;
    if (split == 0 || len - split >= FS_NAME_LEN)
        return -EINVAL;
    for (i = 0; i < split; i++)
        dir[i] = path[i];
    dir[split] = '\0';
    for (i = split; i < len; i++)
        name[i - split] = path[i];
    name[len - split] = '\0';
    return fs_find(dir, name, type);
}

static void sys_copy_name(char *dst, const char *src, int max)
{
    int i = 0;
    while (src[i] != '\0' && i < max - 1)
    {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

int sys_open(const char *path, int flags)
{
    struct proc *p = proc_current();
    int id, i;
    proc_preempt();
    id = sys_path_lookup(path, FS_FILE);
    if (id == -ENOENT && (flags & SYS_O_CREATE) && path[0] != '/')
    {
        char dir[SYS_PATH_LEN];
        fs_dir_name(p->cwd_inum, dir, sizeof(dir));
        id = fs_create(dir, path, 0);
    }
    if (id < 0)
        return id;
    for (i = 0; i < PROC_MAX_FDS; i++)
    {
        if (p->fd[i].id < 0)
        {
            p->fd[i].id = (int16_t)id;
            p->fd[i].pos = 0;
            return SYS_FD_FIRST + i;
        }
    }
    return -ENOSPC;
}

int sys_close(int fd)
{
    int i = fd - SYS_FD_FIRST;
    struct proc *p = proc_current();
    proc_preempt();
    if (i < 0 || i >= PROC_MAX_FDS || p->fd[i].id < 0)
        return -EBADF;
    p->fd[i].id = -1;
    p->fd[i].pos = 0;
    return 0;
}

int sys_write(int fd, const char *buf, int len)
{
    struct proc *p = proc_current();
    proc_preempt();
    if (len < 0 || (buf == 0 && len > 0))
        return -EINVAL;
    if (fd == SYS_FD_STDOUT)
    {
        int i;
        for (i = 0; i < len; i++)
            hal_console_putc(buf[i]);
        return len;
    }
    if (fd >= SYS_FD_FIRST)
    {
        int idx = fd - SYS_FD_FIRST;
        int id, rc;
        if (idx < 0 || idx >= PROC_MAX_FDS || p->fd[idx].id < 0)
            return -EBADF;
        id = p->fd[idx].id;
        if (fs_is_dev(id))
        {
            int pin = fs_dev_pin(id);
            if (len > 0)
            {
                hal_gpio_configure(pin, GPIO_OUTPUT);
                hal_gpio_write(pin, buf[0] == '1' ? GPIO_HIGH : GPIO_LOW);
            }
            return len;
        }
        rc = fs_write_buf(id, buf, len);
        return rc < 0 ? rc : len;
    }
    return -EBADF;
}

int sys_read(int fd, char *buf, int len)
{
    struct proc *p = proc_current();
    proc_preempt();
    if (len < 0 || (buf == 0 && len > 0))
        return -EINVAL;
    if (len == 0)
        return 0;
    if (fd == SYS_FD_STDIN)
    {
        int c;
        while ((c = hal_console_getc()) < 0)
            sched();
        buf[0] = (char)c;
        return 1;
    }
    if (fd >= SYS_FD_FIRST)
    {
        int idx = fd - SYS_FD_FIRST;
        int id, n;
        if (idx < 0 || idx >= PROC_MAX_FDS || p->fd[idx].id < 0)
            return -EBADF;
        id = p->fd[idx].id;
        if (fs_is_dev(id))
        {
            if (p->fd[idx].pos != 0)
                return 0;
            buf[0] = (char)('0' + hal_gpio_read(fs_dev_pin(id)));
            p->fd[idx].pos = 1;
            return 1;
        }
        n = fs_read(id, p->fd[idx].pos, buf, len);
        if (n > 0)
            p->fd[idx].pos = (uint8_t)(p->fd[idx].pos + n);
        return n;
    }
    return -EBADF;
}

int sys_readdir(const char *path, int index, char *name, int name_len, int *is_dir)
{
    struct proc *p = proc_current();
    int dir_inum, i, count = 0;
    proc_preempt();
    if (name == 0 || name_len <= 0)
        return -EINVAL;
    if (path == 0 || path[0] == '\0')
        dir_inum = p->cwd_inum;
    else
        dir_inum = sys_path_lookup(path, FS_DIR);
    if (dir_inum < 0)
        return dir_inum;
    for (i = 0; i < FS_MAX_INODES; i++)
    {
        struct inode *ip = fs_inode(i);
        if (i != FS_ROOT_INUM && !inode_is_free(ip) && inode_parent(ip) == dir_inum)
        {
            if (count == index)
            {
                sys_copy_name(name, ip->name, name_len);
                if (is_dir)
                    *is_dir = inode_is_dir(ip);
                return 1;
            }
            count++;
        }
    }
    if (dir_inum == FS_DEV_INUM)
    {
        for (i = 0; i < FS_DEV_COUNT; i++)
        {
            if (count == index)
            {
                sys_copy_name(name, fs_dev_name(FS_DEV_BASE + i), name_len);
                if (is_dir)
                    *is_dir = 0;
                return 1;
            }
            count++;
        }
    }
    return 0;
}

int sys_chdir(const char *path)
{
    struct proc *p = proc_current();
    int id = FS_ROOT_INUM;
    proc_preempt();
    if (path != 0 && path[0] != '\0' && strcmp(path, "..") != 0)
    {
        id = sys_path_lookup(path, FS_DIR);
        if (id < 0)
            return -ENOENT;
    }
    p->cwd_inum = id;
    return 0;
}

int sys_getcwd(char *buf, int len)
{
    proc_preempt();
    if (buf == 0 || len <= 0)
        return -EINVAL;
    fs_dir_name(proc_current()->cwd_inum, buf, len);
    return 0;
}

int sys_spawn(void (*entry)(void))
{
    proc_preempt();
    return proc_spawn(entry);
}

void sys_yield(void)
{
    sched();
}

void sys_exit(int status)
{
    proc_exit(status);
}

volatile uint32_t standby_ticks;
int spawn_second_result;

static void standby_task(void)
{
    for (;;)
    {
        standby_ticks++;
        sys_write(SYS_FD_STDOUT, "", 0);
    }
}

int main(void)
{
    hal_init();
    fs_init();
    proc_init(FS_ROOT_INUM);
    if (HAL_PLATFORM == HAL_PLATFORM_QEMU_VIRT)
    {
        proc_spawn(standby_task);
        spawn_second_result = proc_spawn(standby_task);
    }
    userland_run();
    return 0;
}
