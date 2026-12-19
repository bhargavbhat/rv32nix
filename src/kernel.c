#include "rv32nix.h"
#include "rv32fs.h"
#include "userland.h"
#include "process.h"
#include "syscall.h"
#include "isa.h"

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

void trap_handler(void)
{
    uint32_t cause = isa_trap_cause();
    if (isa_trap_is_irq(cause) && kctx.hal && kctx.hal->timer_irq &&
            kctx.hal->timer_irq(isa_trap_code(cause)))
    {
        kctx.irq_count++;
        kctx.need_sched = 1;
        return;
    }
    trap_halt(cause, isa_trap_epc(), isa_trap_info_word());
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

static uint8_t *fd_open_state(int fd)
{
    uint8_t *open;
    if (fd < SYS_FD_FIRST || fd >= SYS_FD_FIRST + PROC_MAX_FDS)
        return 0;
    open = proc_open_state(proc_current_pid(), fd - SYS_FD_FIRST);
    if (open == 0 || rv32fs_open_valid(open) == 0)
        return 0;
    return open;
}

int sys_open(const char *path, int flags)
{
    int id;
    uint8_t *open;
    uint8_t of;
    sched(0);
    if (!str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    id = rv32fs_find(proc_current()->cwd, path, RV32FS_FILE);
    if (id == -ENOENT && (flags & SYS_O_CREATE) != 0 && path[0] != '/')
        id = rv32fs_create(proc_current()->cwd, path);
    if (id < 0)
        return id;
    if ((flags & SYS_O_TRUNC) != 0 && !rv32fs_is_dev(id))
    {
        int trc = rv32fs_write_at(id, 0, 0, 0);
        if (trc < 0)
            return trc;
        id = (int)kctx.fs_work.id;
    }
    {
        int slot;
        open = 0;
        for (slot = 0; slot < PROC_MAX_FDS; slot++)
        {
            uint8_t *cand = proc_open_state(proc_current_pid(), slot);
            if (cand != 0 && rv32fs_open_valid(cand) == 0)
            {
                open = cand;
                break;
            }
        }
        if (open == 0)
            return -ENOSPC;
        if (rv32fs_is_dev(id))
        {
            of = (uint8_t)(RV32FS_OPEN_VALID |
                           ((flags & SYS_O_WRITE) != 0 ? RV32FS_OPEN_WRITE : RV32FS_OPEN_READ) |
                           RV32FS_OPEN_DEVICE);
            if (id >= RV32FS_DEV_TTYS0)
                of = (uint8_t)(of | RV32FS_OPEN_TTY);
            rv32fs_open_set(open, (uint8_t)rv32fs_dev_pin(id), of);
        }
        else
        {
            of = (uint8_t)(RV32FS_OPEN_VALID |
                           ((flags & SYS_O_WRITE) != 0 ? RV32FS_OPEN_WRITE : RV32FS_OPEN_READ));
            if ((flags & SYS_O_APPEND) != 0)
                of = (uint8_t)(of | RV32FS_OPEN_APPEND);
            rv32fs_open_set(open, (uint8_t)id, of);
        }
        return SYS_FD_FIRST + slot;
    }
}

int sys_close(int fd)
{
    uint8_t *open;
    sched(0);
    open = fd_open_state(fd);
    if (open == 0)
        return -EBADF;
    rv32fs_open_clear(open);
    return 0;
}

int sys_lseek(int fd, int offset, int whence)
{
    uint8_t *open;
    int base = 0;
    int target;
    uint8_t flags;
    sched(0);
    open = fd_open_state(fd);
    if (open == 0)
        return -EBADF;
    flags = rv32fs_open_flags(open);
    if ((flags & RV32FS_OPEN_DEVICE) != 0)
        return -ENODEV;
    if (whence == SYS_SEEK_SET)
        base = 0;
    else if (whence == SYS_SEEK_CUR)
        base = (int)rv32fs_open_offset(open);
    else if (whence == SYS_SEEK_END)
    {
        int sz = rv32fs_size(rv32fs_open_id(open));
        if (sz < 0)
            return sz;
        base = sz;
    }
    else
        return -EINVAL;
    target = base + offset;
    if (target < 0 || target > 511)
        return -EINVAL;
    rv32fs_open_set_offset(open, (uint16_t)target);
    return target;
}

int sys_remove(const char *path)
{
    int id;
    int pid;
    int slot;
    sched(0);
    if (!str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    id = rv32fs_find(proc_current()->cwd, path, RV32FS_FILE);
    if (id < 0)
        return id;
    if (rv32fs_is_dev(id))
        return -ENODEV;
    for (pid = 0; pid < MAX_PROCS; pid++)
    {
        for (slot = 0; slot < PROC_MAX_FDS; slot++)
        {
            uint8_t *open = proc_open_state(pid, slot);
            if (open != 0 && rv32fs_open_valid(open) &&
                    (rv32fs_open_flags(open) & RV32FS_OPEN_DEVICE) == 0 &&
                    rv32fs_open_id(open) == (uint8_t)id)
                return -EBUSY;
        }
    }
    return rv32fs_remove(id);
}

int sys_rename(const char *oldpath, const char *newpath)
{
    int id;
    int cwd;
    const char *name;
    int nlen = 0;
    sched(0);
    if (!str_ok(oldpath, SYS_PATH_LEN) || !str_ok(newpath, SYS_PATH_LEN))
        return -EFAULT;
    id = rv32fs_find(proc_current()->cwd, oldpath, RV32FS_FILE);
    if (id < 0)
        return id;
    if (rv32fs_is_dev(id))
        return -ENODEV;
    cwd = proc_current()->cwd;
    name = newpath;
    if (newpath[0] == '/')
        name = newpath + 1;
    else if (cwd != RV32FS_ROOT_INUM)
        return -EINVAL;
    while (name[nlen] != 0)
    {
        if (name[nlen] == '/')
            return -EINVAL;
        nlen++;
    }
    if (nlen == 0)
        return -EINVAL;
    if (nlen > 7)
        return -ENAMETOOLONG;
    return rv32fs_rename(id, name);
}

__attribute__((noinline)) static int pipe_write(const char *buf, int len)
{
    int n = 0;
    while (n < len && kctx.pipe.count < RV32PIPE_BYTES)
    {
        kctx.pipe.buf[kctx.pipe.head] = (uint8_t)buf[n];
        kctx.pipe.head++;
        if (kctx.pipe.head >= RV32PIPE_BYTES)
            kctx.pipe.head = 0;
        kctx.pipe.count++;
        n++;
    }
    return n;
}

__attribute__((noinline)) static int pipe_read(char *buf, int len)
{
    int n = 0;
    while (n < len && kctx.pipe.count > 0)
    {
        buf[n] = (char)kctx.pipe.buf[kctx.pipe.tail];
        kctx.pipe.tail++;
        if (kctx.pipe.tail >= RV32PIPE_BYTES)
            kctx.pipe.tail = 0;
        kctx.pipe.count--;
        n++;
    }
    return n;
}

int sys_redirect(int fd, int kind)
{
    struct proc *p = proc_current();
    sched(0);
    if ((fd != SYS_FD_STDIN && fd != SYS_FD_STDOUT) ||
            (kind != SYS_REDIRECT_CONSOLE && kind != SYS_REDIRECT_PIPE &&
             kind != SYS_REDIRECT_QUERY))
        return -EINVAL;
    if (fd == SYS_FD_STDOUT)
    {
        if (kind == SYS_REDIRECT_QUERY)
            return (p->redirect & PROC_STDOUT_PIPE) != 0 ? SYS_REDIRECT_PIPE : SYS_REDIRECT_CONSOLE;
        if (kind == SYS_REDIRECT_PIPE)
        {
            kctx.pipe.head = 0;
            kctx.pipe.tail = 0;
            kctx.pipe.count = 0;
            kctx.pipe.writer_done = 0;
            p->redirect = (uint8_t)(p->redirect | PROC_STDOUT_PIPE);
        }
        else
        {
            kctx.pipe.writer_done = 1;
            p->redirect = (uint8_t)(p->redirect & ~PROC_STDOUT_PIPE);
        }
    }
    else
    {
        if (kind == SYS_REDIRECT_QUERY)
            return (p->redirect & PROC_STDIN_PIPE) != 0 ? SYS_REDIRECT_PIPE : SYS_REDIRECT_CONSOLE;
        if (kind == SYS_REDIRECT_PIPE)
            p->redirect = (uint8_t)(p->redirect | PROC_STDIN_PIPE);
        else
            p->redirect = (uint8_t)(p->redirect & ~PROC_STDIN_PIPE);
    }
    return 0;
}

__attribute__((noinline)) static int con_read(char *buf, int len)
{
    int i;
    for (i = 0; i < len; i++)
    {
        int c;
        while ((c = hal_console_getc()) < 0)
            sched(1);
        buf[i] = (char)c;
    }
    return len;
}

__attribute__((noinline)) static int con_write(const char *buf, int len)
{
    int i;
    for (i = 0; i < len; i++)
        hal_console_putc(buf[i]);
    return len;
}

int sys_write(int fd, const char *buf, int len)
{
    uint8_t *open;
    uint8_t flags;
    uint8_t id;
    int rc;
    uint16_t offset;
    sched(0);
    if (len < 0 || (buf == 0 && len > 0))
        return -EINVAL;
    if (len > 0 && !is_ro_ptr(buf, len))
        return -EFAULT;
    if (fd == SYS_FD_STDOUT)
    {
        if ((proc_current()->redirect & PROC_STDOUT_PIPE) != 0)
            return pipe_write(buf, len);
        return con_write(buf, len);
    }
    open = fd_open_state(fd);
    if (open == 0)
        return -EBADF;
    flags = rv32fs_open_flags(open);
    id = rv32fs_open_id(open);
    if ((flags & RV32FS_OPEN_DEVICE) != 0)
    {
        int pin = (int)id;
        if ((flags & RV32FS_OPEN_TTY) != 0)
        {
            if (pin >= 17)
                return -ENODEV;
            return con_write(buf, len);
        }
        if (len > 0 && rv32fs_open_offset(open) == 0)
        {
            hal_gpio_configure(pin, GPIO_OUTPUT);
            hal_gpio_write(pin, buf[0] == '1' ? GPIO_HIGH : GPIO_LOW);
        }
        rv32fs_open_set_offset(open, 1);
        return len;
    }
    offset = rv32fs_open_offset(open);
    rc = rv32fs_write_at(id, (flags & RV32FS_OPEN_APPEND) != 0 ? -1 : (int)offset, buf, len);
    if (rc < 0)
        return rc;
    open = proc_open_state(proc_current_pid(), fd - SYS_FD_FIRST);
    if ((rv32fs_open_flags(open) & RV32FS_OPEN_APPEND) == 0)
        rv32fs_open_set_offset(open, (uint16_t)(rv32fs_open_offset(open) + (uint16_t)rc));
    return rc;
}

__attribute__((noinline)) int sys_read(int fd, char *buf, int len)
{
    uint8_t *open;
    uint8_t flags;
    uint8_t id;
    sched(0);
    if (len < 0 || (buf == 0 && len > 0))
        return -EINVAL;
    if (len == 0)
        return 0;
    if (!is_rw_ptr(buf, len))
        return -EFAULT;
    if (fd == SYS_FD_STDIN)
    {
        if ((proc_current()->redirect & PROC_STDIN_PIPE) != 0)
            return pipe_read(buf, len);
        return con_read(buf, 1);
    }
    {
        int n;
        uint16_t offset;
        open = fd_open_state(fd);
        if (open == 0)
            return -EBADF;
        flags = rv32fs_open_flags(open);
        id = rv32fs_open_id(open);
        offset = rv32fs_open_offset(open);
        if ((flags & RV32FS_OPEN_DEVICE) != 0)
        {
            if ((flags & RV32FS_OPEN_TTY) != 0)
            {
                if ((int)id >= 17)
                    return -ENODEV;
                return con_read(buf, len);
            }
            if (offset != 0)
                return 0;
            buf[0] = (char)('0' + hal_gpio_read((int)id));
            rv32fs_open_set_offset(open, 1);
            return 1;
        }
        n = rv32fs_read(id, (int)offset, buf, len);
        if (n > 0)
            rv32fs_open_set_offset(open, (uint16_t)(offset + (uint16_t)n));
        return n;
    }
}


int sys_stat(const char *path, struct sys_stat *st)
{
    int id;
    sched(0);
    if (st == 0 || path == 0 || path[0] == '\0')
        return -EINVAL;
    if (!is_rw_ptr(st, (int)sizeof(*st)) || !str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    id = rv32fs_find(proc_current()->cwd, path, RV32FS_ANY);
    if (id < 0)
        return id;
    if (id == RV32FS_ROOT_INUM || id == RV32FS_DEV_DIR)
    {
        st->size = 0;
        st->is_dir = 1;
        return 0;
    }
    if (rv32fs_is_dev(id))
    {
        st->size = 0;
        st->is_dir = 0;
        return 0;
    }
    {
        int size = rv32fs_size(id);
        if (size < 0)
            return size;
        st->size = (uint16_t)size;
    }
    st->is_dir = 0;
    return 0;
}

int sys_ps_line(int index, char *buf, int len)
{
    struct proc *p;
    int pos = 0;
    int status;
    int digit;
    char state;
    sched(0);
    if (buf == 0 || len < 16 || index < 0 || index >= MAX_PROCS)
        return -EINVAL;
    if (!is_rw_ptr(buf, len))
        return -EFAULT;
    p = &kctx.procs[index];
    if (p->state == PROC_UNUSED)
        state = 'U';
    else if (p->state == PROC_READY || p->state == PROC_RUNNING)
        state = 'R';
    else if (p->state == PROC_STOPPED)
        state = 'S';
    else
        state = 'Z';
    buf[pos++] = (char)('0' + index);
    buf[pos++] = ' ';
    buf[pos++] = state;
    buf[pos++] = ' ';
    rv32fs_dir_name(p->cwd, buf + pos, len - pos);
    pos += (int)strlen(buf + pos);
    buf[pos++] = ' ';
    status = p->status;
    if (status >= 100)
    {
        if (pos < len - 1)
            buf[pos++] = '1';
        status -= 100;
    }
    digit = 0;
    while (status >= 10)
    {
        digit++;
        status -= 10;
    }
    if ((digit != 0 || p->status >= 100) && pos < len - 1)
        buf[pos++] = (char)('0' + digit);
    if (pos < len - 1)
        buf[pos++] = (char)('0' + status);
    buf[pos] = '\0';
    return 1;
}

int sys_readdir(const char *path, int index, char *name, int name_len, int *is_dir)
{
    struct proc *p = proc_current();
    int dir_inum;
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
        dir_inum = rv32fs_find(proc_current()->cwd, path, RV32FS_DIR);
    if (dir_inum < 0)
        return dir_inum;
    return rv32fs_readdir(dir_inum, index, name, name_len, is_dir);
}

int sys_chdir(const char *path)
{
    struct proc *p = proc_current();
    int id = RV32FS_ROOT_INUM;
    sched(0);
    if (path != 0 && path[0] != '\0' && !str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    if (path != 0 && path[0] != '\0' && strcmp(path, "..") != 0)
    {
        id = rv32fs_find(proc_current()->cwd, path, RV32FS_DIR);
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
    rv32fs_dir_name(proc_current()->cwd, buf, len);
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
    if (rv32fs_init() != 0)
        panic("filesystem init failed");
    printk("Kernel initialized");
    printk("Filesystem mounted");
    printk("Ready for commands");
    proc_init(RV32FS_ROOT_INUM);
    userland_run();
    return 0;
}
