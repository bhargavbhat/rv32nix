#include "rv32nix.h"
#include "filesystem.h"
#include "userland.h"
#include "process.h"
#include "syscall.h"

extern char _stext;
extern char _etext;

void panic(const char *msg)
{
    while (*msg != '\0')
    {
        hal_console_putc(*msg);
        msg++;
    }
    hal_console_putc('\r');
    hal_console_putc('\n');
    for (;;)
    {
    }
}

static int range_ok(const void *ptr, int len, uintptr_t lo, uintptr_t hi)
{
    uintptr_t a = (uintptr_t)ptr;
    if (len < 0 || a < lo || a > hi)
        return 0;
    return (uintptr_t)len <= hi - a;
}

static int is_ro_ptr(const char *s, int len)
{
    if (range_ok(s, len, (uintptr_t)&_stext, (uintptr_t)&_etext))
        return 1;
    return range_ok(s, len, (uintptr_t)&uctx,
                    (uintptr_t)&uctx + sizeof(struct uctx));
}

static int is_rw_ptr(void *s, int len)
{
    uintptr_t globals = (uintptr_t)&uctx.input_buffer;
    if (range_ok(s, len, globals, (uintptr_t)&uctx + sizeof(struct uctx)))
        return 1;
    return proc_stack_ok(s, len);
}

static int str_ok(const char *s, int max)
{
    uintptr_t a, hi;
    int i;
    if (s == 0 || max < 0)
        return 0;
    a = (uintptr_t)s;
    if (a >= (uintptr_t)&_stext && a < (uintptr_t)&_etext)
        hi = (uintptr_t)&_etext;
    else if (a >= (uintptr_t)&uctx &&
             a < (uintptr_t)&uctx + sizeof(struct uctx))
        hi = (uintptr_t)&uctx + sizeof(struct uctx);
    else
        return 0;
    if ((uintptr_t)max >= hi - a)
        return 0;
    for (i = 0; i <= max; i++)
    {
        if (s[i] == '\0')
            return 1;
    }
    return 0;
}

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
    console_write_hex(hal_ticks());
    console_write("] ");
    console_write_line(msg);
}

static void trap_halt(uint32_t cause, uint32_t mepc, uint32_t mtval)
{
    console_write("trap ");
    console_write_hex(cause);
    console_write(" 0x");
    console_write_hex(mepc);
    console_write(" 0x");
    console_write_hex(mtval);
    console_newline();
    for (;;)
    {
    }
}

struct kctx kctx;

void trap_handler(struct trap_frame *frame)
{
    uint32_t cause = csr_read_mcause();
    (void)frame;
    if ((int32_t)cause < 0 && kctx.hal && kctx.hal->timer_irq &&
            kctx.hal->timer_irq(cause & 0xFFu))
    {
        kctx.irq_count++;
        kctx.need_sched = 1;
        return;
    }
    trap_halt(cause, csr_read_mepc(), csr_read_mtval());
}

int str_cat(char *dst, int pos, int len, const char *src)
{
    if (dst == 0 || len <= 0)
        return pos;
    if (pos < 0)
        pos = 0;
    while (*src != '\0' && pos < len - 1)
        dst[pos++] = *src++;
    dst[pos] = '\0';
    return pos;
}

int sys_open(const char *path, int flags)
{
    struct proc *p = proc_current();
    int id, i;
    sched(0);
    if (!str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    id = fs_find(proc_current()->cwd, path, FS_FILE);
    if (id == -ENOENT && (flags & SYS_O_CREATE) && path[0] != '/')
        id = fs_create(p->cwd, path, 0);
    if (id < 0)
        return id;
    if ((flags & SYS_O_TRUNC) && !fs_is_dev(id))
    {
        int rc = fs_truncate(id);
        if (rc < 0)
            return rc;
    }
    for (i = 0; i < PROC_MAX_FDS; i++)
    {
        if (proc_fd_table(proc_current_pid())[i].id < 0)
        {
            proc_fd_table(proc_current_pid())[i].id = (int8_t)id;
            proc_fd_table(proc_current_pid())[i].pos = 0;
            return SYS_FD_FIRST + i;
        }
    }
    return -ENOSPC;
}

static struct proc_fd *fd_slot(int fd)
{
    struct proc_fd *tab = proc_fd_table(proc_current_pid());
    int i = fd - SYS_FD_FIRST;
    if (tab == 0 || i < 0 || i >= PROC_MAX_FDS || tab[i].id < 0)
        return 0;
    return &tab[i];
}

int sys_close(int fd)
{
    struct proc_fd *slot;
    sched(0);
    slot = fd_slot(fd);
    if (slot == 0)
        return -EBADF;
    slot->id = -1;
    slot->pos = 0;
    return 0;
}

int sys_write(int fd, const char *buf, int len)
{
    struct proc_fd *slot;
    int id, rc;
    sched(0);
    if (len < 0 || (buf == 0 && len > 0))
        return -EINVAL;
    if (len > 0 && !is_ro_ptr(buf, len))
        return -EFAULT;
    if (fd == SYS_FD_STDOUT)
    {
        int i;
        for (i = 0; i < len; i++)
            hal_console_putc(buf[i]);
        return len;
    }
    slot = fd_slot(fd);
    if (slot == 0)
        return -EBADF;
    id = slot->id;
    if (fs_is_dev(id))
    {
        int pin = fs_dev_pin(id);
        if (len > 0 && slot->pos == 0)
        {
            hal_gpio_configure(pin, GPIO_OUTPUT);
            hal_gpio_write(pin, buf[0] == '1' ? GPIO_HIGH : GPIO_LOW);
        }
        slot->pos = 1;
        return len;
    }
    rc = fs_write_at(id, slot->pos, buf, len);
    if (rc < 0)
        return rc;
    slot->pos = (uint8_t)(slot->pos + rc);
    return rc;
}

__attribute__((noinline)) int sys_read(int fd, char *buf, int len)
{
    sched(0);
    if (len < 0 || (buf == 0 && len > 0))
        return -EINVAL;
    if (len == 0)
        return 0;
    if (!is_rw_ptr(buf, len))
        return -EFAULT;
    if (fd == SYS_FD_STDIN)
    {
        int c;
        while ((c = hal_console_getc()) < 0)
            sched(1);
        buf[0] = (char)c;
        return 1;
    }
    if (fd >= SYS_FD_FIRST)
    {
        struct proc_fd *slot = fd_slot(fd);
        int id, n;
        if (slot == 0)
            return -EBADF;
        id = slot->id;
        if (fs_is_dev(id))
        {
            if (slot->pos != 0)
                return 0;
            buf[0] = (char)('0' + hal_gpio_read(fs_dev_pin(id)));
            slot->pos = 1;
            return 1;
        }
        n = fs_read(id, slot->pos, buf, len);
        if (n > 0)
            slot->pos = (uint8_t)(slot->pos + n);
        return n;
    }
    return -EBADF;
}

int sys_readdir(const char *path, int index, char *name, int name_len, int *is_dir)
{
    struct proc *p = proc_current();
    int dir_inum, i, count = 0;
    sched(0);
    if (name == 0 || name_len <= 0)
        return -EINVAL;
    if (!is_rw_ptr(name, name_len) || (is_dir && !is_rw_ptr(is_dir, (int)sizeof(*is_dir))))
        return -EFAULT;
    if (path != 0 && path[0] != '\0' && !str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    if (path == 0 || path[0] == '\0')
        dir_inum = p->cwd;
    else
        dir_inum = fs_find(proc_current()->cwd, path, FS_DIR);
    if (dir_inum < 0)
        return dir_inum;
    for (i = 0; i < FS_MAX_INODES; i++)
    {
        struct inode *ip = fs_inode(i);
        if (i != FS_ROOT_INUM && !inode_is_free(ip) && inode_parent(ip) == dir_inum)
        {
            if (count == index)
            {
                str_cat(name, 0, name_len, ip->name);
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
                fs_dev_name(FS_DEV_BASE + i, name, name_len);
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
    sched(0);
    if (path != 0 && path[0] != '\0' && !str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    if (path != 0 && path[0] != '\0' && strcmp(path, "..") != 0)
    {
        id = fs_find(proc_current()->cwd, path, FS_DIR);
        if (id < 0)
            return -ENOENT;
    }
    p->cwd = id;
    return 0;
}

int sys_getcwd(char *buf, int len)
{
    sched(0);
    if (buf == 0 || len <= 0)
        return -EINVAL;
    if (!is_rw_ptr(buf, len))
        return -EFAULT;
    fs_dir_name(proc_current()->cwd, buf, len);
    return 0;
}

int sys_spawn(void (*entry)(void))
{
    uintptr_t e = (uintptr_t)entry;
    sched(0);
    if (e < (uintptr_t)&_stext || e >= (uintptr_t)&_etext)
        return -EFAULT;
    return proc_spawn(entry);
}

int sys_kill(int pid, int sig)
{
    sched(0);
    return proc_kill(pid, sig);
}

void sys_yield(void)
{
    sched(1);
}

void sys_exit(int status)
{
    proc_exit(status);
}

int sys_wait(int pid)
{
    sched(0);
    return proc_wait(pid);
}

int main(void)
{
    hal_init();
    fs_init();
    proc_init(FS_ROOT_INUM);
    userland_run();
    return 0;
}
