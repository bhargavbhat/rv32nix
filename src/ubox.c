#include "applets.h"
#include "uapi.h"
#include "process.h"
#include "kctx.h"

static int ubox_usage(void)
{
    u_error(-EINVAL);
    return -1;
}

static int ubox_simple(int argc, int cmd)
{
    int rc;
    if (argc < (cmd >= UBOX_MKDIR ? 2 : 3))
        return ubox_usage();
    if (cmd == UBOX_MKDIR)
        rc = sys_mkdir(u_arg(1));
    else if (cmd == UBOX_RMDIR)
        rc = sys_rmdir(u_arg(1));
    else
        rc = sys_rename(u_arg(1), u_arg(2));
    if (rc < 0)
        u_error(rc);
    return rc;
}

static int ubox_echo(int argc)
{
    int i;
    for (i = 1; i < argc; i++)
    {
        const char *a = u_arg(i);
        int rc;
        if (i > 1)
            uspace();
        rc = uputs(a);
        if (rc < 0)
        {
            u_error(rc);
            return -1;
        }
    }
    i = unewline();
    if (i < 0)
    {
        u_error(i);
        return -1;
    }
    return 0;
}

static int ubox_ls(int argc)
{
    int index;
    const char *path = argc > 1 ? u_arg(1) : "";
    if (argc > 1 && sys_stat(path, &tool.ls.st) == 0 &&
            tool.ls.st.is_dir == 0)
    {
        put_u16(tool.ls.st.size);
        uspace();
        uputs(path);
        unewline();
        return 0;
    }
    for (index = 0;; index++)
    {
        int rc = sys_readdir(path, index, tool.ls.name, NAME_LEN,
                             &tool.ls.st);
        int is_dir;
        if (rc < 0)
        {
            u_error(rc);
            return rc;
        }
        if (rc == 0)
            break;
        is_dir = tool.ls.st.is_dir != 0;
        if (is_dir != 0)
        {
            uputs("dir ");
            uputs(tool.ls.name);
            uputs("/");
        }
        else
        {
            put_u16(tool.ls.st.size);
            uspace();
            uputs(tool.ls.name);
        }
        unewline();
    }
    return 0;
}

static int ubox_cat(int argc)
{
    int start = 1;
    if (start >= argc && (int)utask->in_fd == SYS_FD_STDIN)
        return ubox_usage();
    do
    {
        int fd = -1;
        char ch = '\n';
        if (start < argc)
        {
            fd = sys_open(u_arg(start), SYS_O_READ);
            if (fd < 0)
                u_error(fd);
        }
        if (start >= argc || fd >= 0)
        {
            while (u_read_byte(fd, &ch) > 0)
                uout_write(&ch, 1);
            if (ch != '\n')
                unewline();
            if (fd >= 0)
                sys_close(fd);
        }
        start++;
    }
    while (start < argc);
    return 0;
}

static int ubox_rm(int argc)
{
    int i;
    int rc = 0;
    if (argc < 2)
        return ubox_usage();
    for (i = 1; i < argc; i++)
    {
        int r = sys_remove(u_arg(i));
        if (r < 0)
        {
            u_error(r);
            rc = r;
        }
    }
    return rc;
}

__attribute__((noinline)) int ubox_main(int cmd, int argc)
{
    int rc;
    switch (cmd)
    {
    case UBOX_ECHO:
        return ubox_echo(argc);
    case UBOX_CD:
        rc = sys_chdir(argc > 1 ? u_arg(1) : "/");
        if (rc < 0)
        {
            u_error(rc);
            return rc;
        }
        return 0;
    case UBOX_PWD:
        rc = sys_getcwd((char *)utask->input_buffer, INPUT_LEN);
        if (rc < 0)
        {
            u_error(rc);
            return rc;
        }
        uputs((char *)utask->input_buffer);
        unewline();
        return 0;
    case UBOX_LS:
        return ubox_ls(argc);
    case UBOX_CAT:
        return ubox_cat(argc);
    case UBOX_CP:
        if (argc < 3)
            return ubox_usage();
        return u_copy_paths(u_arg(1), u_arg(2));
    case UBOX_RM:
        return ubox_rm(argc);
    case UBOX_MV:
        return ubox_simple(argc, UBOX_MV);
    case UBOX_MKDIR:
        return ubox_simple(argc, UBOX_MKDIR);
    case UBOX_RMDIR:
        return ubox_simple(argc, UBOX_RMDIR);
    case UBOX_MOUNT:
        rc = sys_mount(argc > 1 ? u_arg(1) : 0);
        if (rc < 0)
            u_error(rc);
        return rc;
    case UBOX_UMOUNT:
        rc = sys_umount(argc > 1 ? u_arg(1) : 0);
        if (rc < 0)
            u_error(rc);
        return rc;
    case UBOX_PS:
    {
        static const char states[] = "URRSZZZZ";
        int index;
        for (index = 0; index < CFG_MAX_PROCS; index++)
        {
            int info = sys_ps_info(index);
            if (info < 0)
                continue;
            put_u16(index);
            uspace();
            uout_write(&states[(unsigned int)info & 7u], 1);
            unewline();
        }
        return 0;
    }
    case UBOX_KILL:
    {
        int pid;
        int sig;
        if (argc < 3)
            return ubox_usage();
        pid = u_arg(1)[0] - '0';
        sig = u_arg(2)[0] - '0';
        rc = sys_kill(pid, sig);
        if (rc < 0)
            u_error(rc);
        return rc;
    }
    case UBOX_SLEEP:
    {
        const char *a;
        uint32_t ms = 0;
        uint32_t start;
        int i;
        if (argc < 2)
            return ubox_usage();
        a = u_arg(1);
        for (i = 0; a[i] >= '0' && a[i] <= '9'; i++)
            ms = ms * 10u + (uint32_t)(a[i] - '0');
        start = sys_time();
        ms *= 1000u;
        while ((uint32_t)(sys_time() - start) < ms)
            sys_yield();
        return 0;
    }
    case UBOX_DATE:
    case UBOX_UPTIME:
    {
        uint32_t ms = sys_time();
        uint32_t sec = 0;
        while (ms >= 1000u)
        {
            ms -= 1000u;
            sec++;
        }
        put_u16((uint16_t)sec);
        unewline();
        return 0;
    }
    case UBOX_TRUE:
        return 0;
    case UBOX_FALSE:
        return -1;
    case UBOX_TEST:
    {
        int mode;
        int ok;
        const char *flag;
        if (argc < 3)
            return ubox_usage();
        flag = u_arg(1);
        if (flag[0] != '-' || flag[2] != '\0')
            return ubox_usage();
        if (flag[1] == 'e')
            mode = 0;
        else if (flag[1] == 'f')
            mode = 1;
        else if (flag[1] == 'd')
            mode = 2;
        else
            return ubox_usage();
        if (sys_stat(u_arg(2), &tool.ls.st) != 0)
            return -1;
        ok = mode == 0 ||
             (mode == 1 && tool.ls.st.is_dir == 0) ||
             (mode == 2 && tool.ls.st.is_dir != 0);
        return ok != 0 ? 0 : -1;
    }
    case UBOX_JOBS:
    {
        static const char states[] = "URRSZZZZ";
        int st;
        bg_reap();
        st = bg_state();
        if (st == PROC_UNUSED)
            return 0;
        put_u16(kctx.bg_pid);
        uspace();
        uout_write(&states[(unsigned int)st & 7u], 1);
        unewline();
        return 0;
    }
    case UBOX_FG:
    {
        int target = (int)kctx.bg_pid;
        int frc;
        int st = bg_state();
        if (st == PROC_ZOMBIE)
        {
            (void)sys_wait(target);
            kctx.bg_pid = 0xFF;
            return 0;
        }
        if (st == PROC_UNUSED)
        {
            u_error(-ESRCH);
            return -1;
        }
        kctx.fg_pid = (uint8_t)target;
        frc = sys_wait(target);
        kctx.fg_pid = kctx.current_pid;
        kctx.bg_pid = 0xFF;
        if (frc < 0)
            u_error(frc);
        return frc;
    }
    default:
        return -1;
    }
}
