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
    return len >= 0 && a >= lo && a <= hi &&
           (uintptr_t)len <= hi - a;
}

static int is_ro_ptr(const char *s, int len)
{
    return range_ok(s, len, (uintptr_t)&_stext, (uintptr_t)&_etext) ||
           range_ok(s, len, (uintptr_t)&uctx,
                    (uintptr_t)&uctx + sizeof(struct uctx));
}

static int is_rw_ptr(void *s, int len)
{
    return range_ok(s, len, (uintptr_t)&uctx.input_buffer,
                    (uintptr_t)&uctx + sizeof(struct uctx)) ||
           proc_stack_ok(s, len);
}

static int str_ok(const char *s, int max)
{
    int i;
    if (max < 0 || !is_ro_ptr(s, max + 1))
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
    open = proc_open_state((int)kctx.current_pid, fd - SYS_FD_FIRST);
    if (open == 0 || rv32fs_open_valid(open) == 0)
        return 0;
    return open;
}

int sys_open(const char *path, int flags)
{
    int id;
    int cwd;
    uint8_t *open;
    uint8_t of;
    int slot;
    sched0();
    if (!str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    open = proc_open_state((int)kctx.current_pid, 0);
    for (slot = 0; slot < PROC_MAX_FDS; slot++)
    {
        if (rv32fs_open_valid(open) == 0)
            break;
        open += RV32FS_OPEN_BYTES;
    }
    if (slot == PROC_MAX_FDS)
        return -ENOSPC;
    cwd = proc_current()->cwd;
    id = rv32fs_find(cwd, path, RV32FS_FILE);
    if (id == -ENOENT && (flags & SYS_O_CREATE) != 0)
        id = rv32fs_create(cwd, path);
    if (id < 0)
        return id;
    if ((flags & SYS_O_TRUNC) != 0 && !rv32fs_is_dev(id))
    {
        int trc = rv32fs_truncate(id);
        if (trc < 0)
            return trc;
    }
    of = RV32FS_OPEN_VALID;
    if (rv32fs_is_dev(id))
    {
        of = (uint8_t)(of | RV32FS_OPEN_DEVICE);
        if (id >= RV32FS_DEV_TTYS0)
            of = (uint8_t)(of | RV32FS_OPEN_TTY);
        id = rv32fs_dev_pin(id);
    }
    else if ((flags & SYS_O_APPEND) != 0)
        of = (uint8_t)(of | RV32FS_OPEN_APPEND);
    rv32fs_open_set(open, (uint16_t)id, of);
    return SYS_FD_FIRST + slot;
}

int sys_close(int fd)
{
    uint8_t *open;
    sched0();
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
    uint16_t flags;
    sched0();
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
    if (target < 0 || target > RV32FS_OPEN_OFFSET_MAX)
        return -EINVAL;
    rv32fs_open_set_offset(open, (uint16_t)target);
    return target;
}

int sys_remove(const char *path)
{
    int id;
    int pid;
    int slot;
    sched0();
    if (!str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    id = rv32fs_find(proc_current()->cwd, path, RV32FS_FILE);
    if (id < 0)
        return id;
    for (pid = 0; pid < MAX_PROCS; pid++)
    {
        uint8_t *open = proc_open_state(pid, 0);
        for (slot = 0; slot < PROC_MAX_FDS; slot++)
        {
            if (rv32fs_open_valid(open) &&
                    (rv32fs_open_flags(open) & RV32FS_OPEN_DEVICE) == 0 &&
                    rv32fs_open_id(open) == (uint16_t)id)
                return -EBUSY;
            open += RV32FS_OPEN_BYTES;
        }
    }
    return rv32fs_remove(id);
}

int sys_rename(const char *oldpath, const char *newpath)
{
    int id;
    int cwd;
    sched0();
    if (!str_ok(oldpath, SYS_PATH_LEN) || !str_ok(newpath, SYS_PATH_LEN))
        return -EFAULT;
    cwd = proc_current()->cwd;
    id = rv32fs_find(cwd, oldpath, RV32FS_ANY);
    if (id < 0)
        return id;
    return rv32fs_rename_path(cwd, id, newpath);
}

__attribute__((noinline)) static int con_read(char *buf, int len)
{
    int i = 0;
    while (i < len)
    {
        int c;
        if (kctx.current_pid != kctx.fg_pid)
        {
            sched(1);
            continue;
        }
        c = hal_console_getc();
        if (c < 0)
        {
            sched(1);
            continue;
        }
        if (c == 3 || c == 26)
        {
            (void)proc_kill((int)kctx.fg_pid, c == 3 ? SIGINT : SIGTSTP);
            sched(1);
            continue;
        }
        buf[i++] = (char)c;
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

static int sys_write_file(uint8_t *open, const char *buf, int len)
{
    int off = (rv32fs_open_flags(open) & RV32FS_OPEN_APPEND) != 0 ?
              -1 : (int)rv32fs_open_offset(open);
    int rc = rv32fs_write_at((int)rv32fs_open_id(open), off, buf, len);
    if (rc >= 0 && (rv32fs_open_flags(open) & RV32FS_OPEN_APPEND) == 0)
        rv32fs_open_set_offset(open,
                               (uint16_t)(rv32fs_open_offset(open) +
                                          (uint16_t)rc));
    return rc;
}

static int sys_write_fd(int fd, const char *buf, int len)
{
    uint8_t *open = fd_open_state(fd);
    uint16_t flags;
    if (open == 0)
        return -EBADF;
    flags = rv32fs_open_flags(open);
    if ((flags & RV32FS_OPEN_DEVICE) == 0)
        return sys_write_file(open, buf, len);
    {
        int pin = (int)rv32fs_open_id(open);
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
}

int sys_write(int fd, const char *buf, int len)
{
    sched0();
    if (len < 0 || (buf == 0 && len > 0))
        return -EINVAL;
    if (len > 0 && !is_ro_ptr(buf, len))
        return -EFAULT;
    if (fd == SYS_FD_STDOUT)
        return con_write(buf, len);
    return sys_write_fd(fd, buf, len);
}

__attribute__((noinline, noipa)) int sys_read(int fd, char *buf, int len)
{
    uint8_t *open;
    uint16_t flags;
    int id;
    sched0();
    if (len == 0)
        return 0;
    if (len < 0 || buf == 0)
        return -EINVAL;
    if (!is_rw_ptr(buf, len))
        return -EFAULT;
    if (fd == SYS_FD_STDIN)
        return con_read(buf, 1);
    {
        int n;
        open = fd_open_state(fd);
        if (open == 0)
            return -EBADF;
        flags = rv32fs_open_flags(open);
        id = (int)rv32fs_open_id(open);
        if ((flags & RV32FS_OPEN_DEVICE) != 0)
        {
            if ((flags & RV32FS_OPEN_TTY) != 0)
            {
                if (id >= 17)
                    return -ENODEV;
                return con_read(buf, len);
            }
            if (rv32fs_open_offset(open) != 0)
                return 0;
            buf[0] = (char)('0' + hal_gpio_read(id));
            rv32fs_open_set_offset(open, 1);
            return 1;
        }
        {
            uint16_t off = rv32fs_open_offset(open);
            n = rv32fs_read(id, (int)off, buf, len);
            if (n > 0)
                rv32fs_open_set_offset(open, (uint16_t)(off + (uint16_t)n));
        }
        return n;
    }
}

int sys_stat(const char *path, struct sys_stat *st)
{
    sched0();
    if (st == 0 || path == 0 || path[0] == '\0')
        return -EINVAL;
    if (!is_rw_ptr(st, (int)sizeof(*st)) || !str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    return rv32fs_stat_path(proc_current()->cwd, path, st);
}

int sys_ps_info(int index)
{
    struct proc *p;
    sched0();
    if (index < 0 || index >= MAX_PROCS)
        return -EINVAL;
    p = &kctx.procs[index];
    return (int)((uint32_t)(p->state & 7u) |
                 ((uint32_t)p->cwd << 8) |
                 ((uint32_t)p->status << 16));
}

int sys_readdir(const char *path, int index, char *name, int name_len, struct sys_stat *st)
{
    int cwd = proc_current()->cwd;
    int dir_inum;
    sched0();
    if (name == 0 || name_len <= 0)
        return -EINVAL;
    if (!is_rw_ptr(name, name_len) ||
            (st != 0 && !is_rw_ptr(st, (int)sizeof(*st))))
        return -EFAULT;
    if (path != 0 && path[0] != '\0' && !str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    if (path == 0 || path[0] == '\0')
        dir_inum = cwd;
    else
        dir_inum = rv32fs_find(cwd, path, RV32FS_DIR);
    if (dir_inum < 0)
        return dir_inum;
    return rv32fs_readdir(dir_inum, index, name, name_len, st);
}

int sys_chdir(const char *path)
{
    int id = RV32FS_ROOT_NODE;
    sched0();
    if (path != 0 && path[0] != '\0')
    {
        if (!str_ok(path, SYS_PATH_LEN))
            return -EFAULT;
        id = rv32fs_find(proc_current()->cwd, path, RV32FS_DIR);
        if (id < 0)
            return -ENOENT;
    }
    proc_current()->cwd = (uint16_t)id;
    return 0;
}

int sys_getcwd(char *buf, int len)
{
    sched0();
    if (buf == 0 || len <= 0)
        return -EINVAL;
    if (!is_rw_ptr(buf, len))
        return -EFAULT;
    return rv32fs_getcwd(proc_current()->cwd, buf, len);
}

int sys_mount(const char *path)
{
    sched0();
    if (path != 0 && !str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    return rv32fs_mount(path);
}

int sys_umount(const char *path)
{
    sched0();
    if (path != 0 && !str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    return rv32fs_umount(path);
}

int sys_mkdir(const char *path)
{
    sched0();
    if (!str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    return rv32fs_mkdir(proc_current()->cwd, path);
}

int sys_rmdir(const char *path)
{
    sched0();
    if (!str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    return rv32fs_rmdir(proc_current()->cwd, path);
}

int sys_spawn(void (*entry)(void))
{
    uintptr_t e = (uintptr_t)entry;
    sched0();
    if (e < (uintptr_t)&_stext || e >= (uintptr_t)&_etext)
        return -EFAULT;
    return proc_spawn(entry);
}

int sys_kill(int pid, int sig)
{
    sched0();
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
    sched0();
    return proc_wait(pid);
}

int main(void)
{
    hal_init();
    if (rv32fs_init() != 0)
        panic("fs init failed");
    proc_init(RV32FS_ROOT_NODE);
    userland_run();
    return 0;
}
