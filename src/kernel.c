#include "rv32nix.h"
#include "rv32fs.h"
#include "userland.h"
#include "process.h"
#include "syscall.h"
#include "isa.h"

extern char _stext;
extern char _etext;

void panic(void)
{
    hal_panic();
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

static int is_rw_ptr(void *s, int len)
{
    return range_ok(s, len, (uintptr_t)&proc_current()->input_buffer[0],
                    (uintptr_t)&proc_current()->input_buffer[CFG_INPUT_LEN]) ||
           range_ok(s, len, (uintptr_t)&tool,
                    (uintptr_t)&tool + sizeof(tool)) ||
           proc_stack_ok(s, len);
}

static int str_ok(const char *s, int max)
{
    int i;
    if (max < 0 || s == 0)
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

struct kctx kctx;

void trap_handler(struct trap_frame *frame)
{
    uint32_t cause = isa_trap_cause();
    int handled = 0;
    if (isa_trap_is_irq(cause))
    {
        uint32_t code = isa_trap_code(cause);
        if (code == 3u)
        {
            isa_clear_soft_irq();
            handled = 1;
        }
        else if (hal_ops.timer_irq(code) != 0)
        {
            handled = 1;
        }
        if (handled != 0)
        {
            kctx.need_sched = 1;
            if (kctx.preempt_count == 0)
                (void)sched_trap_preempt(frame);
            return;
        }
    }
    hal_trap_halt();
    for (;;)
    {
    }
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

static void preempt_hold(void)
{
    kctx.preempt_count++;
}

static void preempt_release(void)
{
    kctx.preempt_count--;
}

static uint8_t *fd_open_state(int fd)
{
    uint8_t *open;
    if (fd < SYS_FD_FIRST ||
            fd >= SYS_FD_FIRST + proc_fd_count((int)kctx.current_pid))
        return 0;
    open = proc_open_state((int)kctx.current_pid, fd - SYS_FD_FIRST);
    if (open == 0 || rv32fs_open_valid(open) == 0)
        return 0;
    return open;
}

static int sys_open_inner(const char *path, int flags);
__attribute__((noinline)) int sys_open(const char *path, int flags)
{
    int rc;
    preempt_hold();
    rc = sys_open_inner(path, flags);
    preempt_release();
    return rc;
}

static int sys_open_inner(const char *path, int flags)
{
    int id;
    uint8_t *open;
    uint8_t of;
    int slot;
    if (!str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    open = proc_open_state((int)kctx.current_pid, 0);
    for (slot = 0; slot < proc_fd_count((int)kctx.current_pid); slot++)
    {
        if (rv32fs_open_valid(open) == 0)
            break;
        open += RV32FS_OPEN_BYTES;
    }
    if (slot == proc_fd_count((int)kctx.current_pid))
        return -ENOSPC;
    id = rv32fs_find(proc_current()->cwd, path, RV32FS_FILE);
    if (id == -ENOENT && (flags & SYS_O_CREATE) != 0)
        id = rv32fs_create(proc_current()->cwd, path);
    else if (id >= 0 && (flags & SYS_O_TRUNC) != 0 &&
             !rv32fs_is_dev(id))
    {
        int trc = rv32fs_truncate(id);
        if (trc < 0)
            return trc;
    }
    if (id < 0)
        return id;
    of = RV32FS_OPEN_VALID;
    if (rv32fs_is_dev(id))
    {
        of = (uint8_t)(of | RV32FS_OPEN_DEVICE);
        id = rv32fs_dev_pin(id);
    }
    else if ((flags & SYS_O_APPEND) != 0)
        of = (uint8_t)(of | RV32FS_OPEN_APPEND);
    rv32fs_open_set(open, (uint16_t)id, of);
    return SYS_FD_FIRST + slot;
}

__attribute__((used)) int sys_dup(int fd)
{
    uint8_t *src = fd_open_state(fd);
    uint8_t *dst;
    int slot;
    if (src == 0)
        return -EBADF;
    dst = proc_open_state((int)kctx.current_pid, 0);
    for (slot = 0; slot < CFG_MAX_FDS; slot++)
    {
        if (rv32fs_open_valid(dst) == 0)
        {
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
            return SYS_FD_FIRST + slot;
        }
        dst += RV32FS_OPEN_BYTES;
    }
    return -ENOSPC;
}

int sys_close(int fd)
{
    uint8_t *open;
    preempt_hold();
    open = fd_open_state(fd);
    if (open == 0)
    {
        preempt_release();
        return -EBADF;
    }
    rv32fs_open_clear(open);
    preempt_release();
    return 0;
}

static int sys_lseek_inner(int fd, int offset, int whence);
int sys_lseek(int fd, int offset, int whence)
{
    int rc;
    preempt_hold();
    rc = sys_lseek_inner(fd, offset, whence);
    preempt_release();
    return rc;
}

static int sys_lseek_inner(int fd, int offset, int whence)
{
    uint8_t *open;
    int base = 0;
    int target;
    uint16_t flags;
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

static int sys_remove_inner(const char *path);
int sys_remove(const char *path)
{
    int rc;
    preempt_hold();
    rc = sys_remove_inner(path);
    preempt_release();
    return rc;
}

static int sys_remove_inner(const char *path)
{
    int id;
    if (!str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    id = rv32fs_find(proc_current()->cwd, path, RV32FS_FILE);
    if (id < 0)
        return id;
    {
        int pid;
        int slot;
        for (pid = 0; pid < MAX_PROCS; pid++)
        {
            for (slot = 0; slot < CFG_MAX_FDS; slot++)
            {
                uint8_t *open = proc_open_state(pid, slot);
                if (rv32fs_open_valid(open) &&
                        (rv32fs_open_flags(open) & RV32FS_OPEN_DEVICE) == 0 &&
                        rv32fs_open_id(open) == (uint8_t)id)
                    return -EBUSY;
            }
        }
    }
    return rv32fs_remove(id);
}

static int sys_rename_inner(const char *oldpath, const char *newpath);
int sys_rename(const char *oldpath, const char *newpath)
{
    int rc;
    preempt_hold();
    rc = sys_rename_inner(oldpath, newpath);
    preempt_release();
    return rc;
}

static int sys_rename_inner(const char *oldpath, const char *newpath)
{
    int id;
    int cwd;
    if (!str_ok(oldpath, SYS_PATH_LEN) || !str_ok(newpath, SYS_PATH_LEN))
        return -EFAULT;
    cwd = proc_current()->cwd;
    id = rv32fs_find(cwd, oldpath, RV32FS_ANY);
    if (id < 0)
        return id;
    return rv32fs_rename_path(cwd, id, newpath);
}

static int con_write(const char *buf, int len);

static int con_line_refill(struct proc *cur)
{
    int n = 0;
    for (;;)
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
        if (c == 8 || c == 127)
        {
            if (n > 0)
            {
                n--;
                (void)con_write("\b \b", 3);
            }
            continue;
        }
        if (c == 21)
        {
            n = 0;
            continue;
        }
        if (c == 4 && n == 0)
        {
            cur->ring_len = 0xFF;
            return 1;
        }
        if (c == 4 || c == '\r' || c == '\n')
        {
            if (c != 4)
            {
                (void)con_write("\r\n", 2);
                cur->input_buffer[n++] = '\n';
            }
            cur->ring_len = (uint8_t)n;
            cur->ring_pos = 0;
            return 1;
        }
        if ((unsigned)(c - 32) < 95 && n < CFG_INPUT_LEN - 1)
        {
            cur->input_buffer[n++] = (char)c;
            (void)con_write((const char *)&c, 1);
        }
    }
}

__attribute__((noinline)) static int con_read(char *buf, int len)
{
    int i = 0;
    struct proc *cur = proc_current();
    while (i < len)
    {
        if (kctx.current_pid != kctx.fg_pid)
        {
            sched(1);
            continue;
        }
        if (cur->ring_len == 0xFF)
        {
            cur->ring_len = 0;
            return i;
        }
        if (cur->ring_len == 0 &&
                con_line_refill(cur) != 0)
            continue;
        buf[i++] = cur->input_buffer[cur->ring_pos++];
        if (cur->ring_pos >= cur->ring_len)
        {
            cur->ring_len = 0;
            cur->ring_pos = 0;
        }
    }
    return len;
}

static int con_write(const char *buf, int len)
{
    int i;
    for (i = 0; i < len; i++)
        hal_console_putc(buf[i]);
    return len;
}

static int sys_write_file(uint8_t *open, const char *buf, int len)
{
    uint8_t flags = rv32fs_open_flags(open);
    int off = (flags & RV32FS_OPEN_APPEND) != 0 ?
              -1 : (int)rv32fs_open_offset(open);
    int rc = rv32fs_write_at((int)rv32fs_open_id(open), off, buf, len);
    if (rc >= 0 && (flags & RV32FS_OPEN_APPEND) == 0)
        rv32fs_open_set_offset(open,
                               (uint16_t)(rv32fs_open_offset(open) +
                                          (uint16_t)rc));
    return rc;
}

static int dev_first_touch(uint8_t *open)
{
    int first = rv32fs_open_offset(open) == 0;
    rv32fs_open_set_offset(open, 1);
    return first;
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
        if (pin >= RV32FS_DEV_COUNT)
        {
            if (pin >= 21)
                return len;
            if (pin >= 17)
                return -ENODEV;
            return con_write(buf, len);
        }
        if (len > 0 && dev_first_touch(open) != 0)
        {
            hal_gpio_configure(pin, GPIO_OUTPUT);
            hal_gpio_write(pin, buf[0] == '1' ? GPIO_HIGH : GPIO_LOW);
        }
        else if (len == 0)
            rv32fs_open_set_offset(open, 1);
        return len;
    }
}

int sys_write(int fd, const char *buf, int len)
{
    if (len < 0 || (len > 0 && buf == 0))
        return -EINVAL;
    if (fd == SYS_FD_STDOUT)
        return con_write(buf, len);
    {
        int rc;
        preempt_hold();
        rc = sys_write_fd(fd, buf, len);
        preempt_release();
        return rc;
    }
}

int sys_read(int fd, char *buf, int len)
{
    uint8_t *open;
    uint16_t flags;
    int id;
    int rc;
    if (len <= 0)
        return len < 0 ? -EINVAL : 0;
    if (buf == 0)
        return -EINVAL;
    if (!is_rw_ptr(buf, len))
        return -EFAULT;
    if (fd == SYS_FD_STDIN)
        return con_read(buf, 1);
    open = fd_open_state(fd);
    if (open == 0)
        return -EBADF;
    flags = rv32fs_open_flags(open);
    id = (int)rv32fs_open_id(open);
    if ((flags & RV32FS_OPEN_DEVICE) != 0 &&
            id >= RV32FS_DEV_COUNT)
    {
        if (id == 21)
            return 0;
        if (id == 22)
        {
            int i;
            for (i = 0; i < len; i++)
                buf[i] = 0;
            return len;
        }
        if (id >= 17)
            return -ENODEV;
        return con_read(buf, len);
    }
    preempt_hold();
    if ((flags & RV32FS_OPEN_DEVICE) != 0)
    {
        if (dev_first_touch(open) != 0)
        {
            buf[0] = (char)('0' + hal_gpio_read(id));
            rc = 1;
        }
        else
            rc = 0;
    }
    else
    {
        uint16_t off = rv32fs_open_offset(open);
        rc = rv32fs_read(id, (int)off, buf, len);
        if (rc > 0)
            rv32fs_open_set_offset(open, (uint16_t)(off + (uint16_t)rc));
    }
    preempt_release();
    return rc;
}

static int sys_stat_inner(const char *path, struct sys_stat *st);
int sys_stat(const char *path, struct sys_stat *st)
{
    int rc;
    preempt_hold();
    rc = sys_stat_inner(path, st);
    preempt_release();
    return rc;
}

static int sys_stat_inner(const char *path, struct sys_stat *st)
{
    return rv32fs_stat_path(proc_current()->cwd, path, st);
}

int sys_ps_info(int index)
{
    if (index < 0 || index >= MAX_PROCS)
        return -1;
    return (int)(kctx.procs[index].state & 7u);
}

static int sys_readdir_inner(const char *path, int index, char *name, int name_len, struct sys_stat *st);
int sys_readdir(const char *path, int index, char *name, int name_len, struct sys_stat *st)
{
    int rc;
    preempt_hold();
    rc = sys_readdir_inner(path, index, name, name_len, st);
    preempt_release();
    return rc;
}

static int sys_readdir_inner(const char *path, int index, char *name, int name_len, struct sys_stat *st)
{
    int cwd = proc_current()->cwd;
    int dir_inum;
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

static int sys_chdir_inner(const char *path);
int sys_chdir(const char *path)
{
    int rc;
    preempt_hold();
    rc = sys_chdir_inner(path);
    preempt_release();
    return rc;
}

static int sys_chdir_inner(const char *path)
{
    int id = RV32FS_ROOT_NODE;
    if (path != 0 && path[0] != '\0')
    {
        if (!str_ok(path, SYS_PATH_LEN))
            return -EFAULT;
        id = rv32fs_find(proc_current()->cwd, path, RV32FS_DIR);
        if (id < 0)
            return -ENOENT;
    }
    proc_current()->cwd = (uint8_t)id;
    return 0;
}

static int sys_getcwd_inner(char *buf, int len);
int sys_getcwd(char *buf, int len)
{
    int rc;
    preempt_hold();
    rc = sys_getcwd_inner(buf, len);
    preempt_release();
    return rc;
}

static int sys_getcwd_inner(char *buf, int len)
{
    if (buf == 0 || len <= 0)
        return -EINVAL;
    return rv32fs_getcwd(proc_current()->cwd, buf, len);
}

static int sys_mount_inner(const char *path);
int sys_mount(const char *path)
{
    int rc;
    preempt_hold();
    rc = sys_mount_inner(path);
    preempt_release();
    return rc;
}

static int sys_mount_inner(const char *path)
{
    return rv32fs_mount(path);
}

static int sys_umount_inner(const char *path);
int sys_umount(const char *path)
{
    int rc;
    preempt_hold();
    rc = sys_umount_inner(path);
    preempt_release();
    return rc;
}

static int sys_umount_inner(const char *path)
{
    return rv32fs_umount(path);
}

static int sys_mkdir_inner(const char *path);
int sys_mkdir(const char *path)
{
    int rc;
    preempt_hold();
    rc = sys_mkdir_inner(path);
    preempt_release();
    return rc;
}

static int sys_mkdir_inner(const char *path)
{
    if (!str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    return rv32fs_mkdir(proc_current()->cwd, path);
}

static int sys_rmdir_inner(const char *path);
int sys_rmdir(const char *path)
{
    int rc;
    preempt_hold();
    rc = sys_rmdir_inner(path);
    preempt_release();
    return rc;
}

static int sys_rmdir_inner(const char *path)
{
    if (!str_ok(path, SYS_PATH_LEN))
        return -EFAULT;
    return rv32fs_rmdir(proc_current()->cwd, path);
}

int sys_spawn(void (*entry)(void))
{
    uintptr_t e = (uintptr_t)entry;
    int rc;
    if (e < (uintptr_t)&_stext || e >= (uintptr_t)&_etext)
        return -EFAULT;
    preempt_hold();
    rc = proc_spawn(entry);
    preempt_release();
    return rc;
}

int sys_kill(int pid, int sig)
{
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
    return proc_wait(pid);
}

int sys_spawn_at(void (*entry)(void), const char *line, int len)
{
    int pid;
    int i;
    struct proc *p;
    if (len < 0 || len > CFG_INPUT_LEN - 1)
        return -EINVAL;
    preempt_hold();
    pid = proc_spawn(entry);
    if (pid >= 0)
    {
        p = &kctx.procs[pid];
        for (i = 0; i < len; i++)
            p->input_buffer[i] = line[i];
        p->input_buffer[len] = '\0';
    }
    preempt_release();
    return pid;
}


__attribute__((used)) uint32_t sys_time(void)
{
    return hal_time_ms();
}

static void init_run(void)
{
    for (;;)
    {
        int pid = proc_spawn(session_run);
        if (pid < 0)
        {
            sched(1);
            continue;
        }
        kctx.fg_pid = (uint8_t)pid;
        (void)proc_wait(pid);
    }
}

int main(void)
{
    hal_init();
    isa_enable_soft_irq();
    if (rv32fs_init() != 0)
        panic();
    proc_init(RV32FS_ROOT_NODE);
    init_run();
    return 0;
}
