#include "applets.h"
#include "uapi.h"

static int ubox_usage(void)
{
    uusage(u_arg(0));
    return -1;
}

static int ubox_simple(int argc, int cmd)
{
    int rc;
    if (argc < ((cmd == UBOX_MKDIR || cmd == UBOX_RMDIR) ? 2 : 3))
        return ubox_usage();
    if (cmd == UBOX_MKDIR)
        rc = sys_mkdir(u_arg(1));
    else if (cmd == UBOX_RMDIR)
        rc = sys_rmdir(u_arg(1));
    else
        rc = sys_rename(u_arg(1), u_arg(2));
    if (rc < 0)
        u_error_path(rc);
    return rc;
}

static int ubox_echo(int argc)
{
    int i;
    const char *a;
    if (argc > 1 && u_arg(1)[0] == '-' && u_arg(1)[1] == 'x' &&
            u_arg(1)[2] == 0)
    {
        char ch;
        static const char hex[] = "0123456789abcdef";
        while (u_read_byte(-1, &ch) > 0)
        {
            unsigned int v = (unsigned int)(unsigned char)ch;
            uctx.num_buf[0] = hex[v >> 4];
            uctx.num_buf[1] = hex[v & 0x0Fu];
            if (uout_write(uctx.num_buf, 2) < 0)
                return -1;
        }
        if (unewline() < 0)
            return -1;
        return 0;
    }
    for (i = 1; i < argc; i++)
    {
        a = u_arg(i);
        if (i > 1)
            uspace();
        if (uout_write(a, ulen(a)) < 0)
        {
            u_error(U_DIAG_NOT_AVAILABLE);
            return -1;
        }
    }
    if (unewline() < 0)
    {
        u_error(U_DIAG_NOT_AVAILABLE);
        return -1;
    }
    return 0;
}

static int ubox_ls(int argc)
{
    int long_mode = 0;
    int path_arg = 0;
    int index;
    const char *path = "";
    if (argc > 1)
    {
        const char *arg = u_arg(1);
        if (arg[0] == '-' && arg[1] == 'l' && arg[2] == 0)
        {
            long_mode = 1;
            if (argc > 2)
                path_arg = 2;
        }
        else
            path_arg = 1;
    }
    if (path_arg != 0)
        path = u_arg(path_arg);
    if (long_mode != 0 && path_arg != 0 &&
            sys_stat(path, &uctx.tool.ls.st) == 0 &&
            uctx.tool.ls.st.is_dir == 0)
    {
        put_u16(uctx.tool.ls.st.size);
        uspace();
        uputs(path);
        unewline();
        return 0;
    }
    for (index = 0;; index++)
    {
        int rc = sys_readdir(path, index, uctx.tool.ls.name, NAME_LEN,
                             &uctx.tool.ls.st);
        int is_dir;
        if (rc < 0)
        {
            u_error(U_DIAG_NOT_FOUND);
            return rc;
        }
        if (rc == 0)
            break;
        is_dir = uctx.tool.ls.st.is_dir != 0;
        if (long_mode != 0)
        {
            if (is_dir)
                uputs("dir ");
            else
            {
                put_u16(uctx.tool.ls.st.size);
                uspace();
            }
        }
        uputs(uctx.tool.ls.name);
        if (is_dir)
            uputs("/");
        if (long_mode != 0)
            unewline();
        else
            uputs("  ");
    }
    if (long_mode == 0)
        unewline();
    return 0;
}

static int ubox_cat(int argc)
{
    int start = 1;
    int number = 0;
    int line = 0;
    if (argc > 1 && scmp(u_arg(1), "-n") == 0)
    {
        number = 1;
        start = 2;
    }
    if (start >= argc && (int)uctx.in_fd == SYS_FD_STDIN)
        return ubox_usage();
    for (;;)
    {
        int fd = -1;
        char ch = '\n';
        int bol = 1;
        if (start < argc)
        {
            fd = sys_open(u_arg(start), SYS_O_READ);
            if (fd < 0)
                u_error(U_DIAG_NOT_FOUND);
        }
        if (start >= argc || fd >= 0)
        {
            while (u_read_byte(fd, &ch) > 0)
            {
                if (number != 0 && bol != 0)
                {
                    line++;
                    put_u16(line);
                    uout_write("\t", 1);
                    bol = 0;
                }
                uout_write(&ch, 1);
                if (number != 0 && ch == '\n')
                    bol = 1;
            }
            if (ch != '\n')
                unewline();
            if (fd >= 0)
                sys_close(fd);
        }
        start++;
        if (start >= argc)
            break;
    }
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
            u_error(r == -EBUSY ? U_DIAG_BUSY : U_DIAG_NOT_FOUND);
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
            u_error(U_DIAG_NOT_FOUND);
            return rc;
        }
        return 0;
    case UBOX_PWD:
        sys_getcwd((char *)uctx.input_buffer, INPUT_LEN);
        uputs((char *)uctx.input_buffer);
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
    case UBOX_RENAME:
        return ubox_simple(argc, UBOX_RENAME);
    case UBOX_MKDIR:
        return ubox_simple(argc, UBOX_MKDIR);
    case UBOX_RMDIR:
        return ubox_simple(argc, UBOX_RMDIR);
    case UBOX_MOUNT:
        rc = sys_mount(argc > 1 ? u_arg(1) : 0);
        if (rc < 0)
            u_error(rc == -ENOENT ? U_DIAG_NOT_FOUND : U_DIAG_NOT_AVAILABLE);
        return rc;
    case UBOX_UMOUNT:
        rc = sys_umount(argc > 1 ? u_arg(1) : 0);
        if (rc < 0)
            u_error(rc == -ENOENT ? U_DIAG_NOT_FOUND :
                    (rc == -EBUSY ? U_DIAG_BUSY : U_DIAG_NOT_AVAILABLE));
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
            u_error(U_DIAG_NOT_FOUND);
        return rc;
    }
    default:
        return -1;
    }
}
