#include "syscall.h"
#include "userland.h"

typedef int (*applet_fn)(int argc, char **argv);

struct applet
{
    const char *name;
    applet_fn main;
};

struct uctx uctx __attribute__((section(".ubss")));

static int cmd_ls(int argc, char **argv);
static int cmd_pwd(int argc, char **argv);
static int cmd_cd(int argc, char **argv);
static int cmd_echo(int argc, char **argv);
static int cmd_cat(int argc, char **argv);
static void put_u16(int v);
static int cmd_cp(int argc, char **argv);
static int cmd_wc(int argc, char **argv);
static int cmd_head(int argc, char **argv);
static int cmd_tail(int argc, char **argv);
static int cmd_stat(int argc, char **argv);
static int cmd_ps(int argc, char **argv);
static int cmd_kill(int argc, char **argv);
static int cmd_rm(int argc, char **argv);
static int cmd_mv(int argc, char **argv);
static int cmd_exit(int argc, char **argv);

static const struct applet applets[] =
{
    {.name = "ls", .main = cmd_ls},
    {.name = "pwd", .main = cmd_pwd},
    {.name = "cd", .main = cmd_cd},
    {.name = "echo", .main = cmd_echo},
    {.name = "cat", .main = cmd_cat},
    {.name = "cp", .main = cmd_cp},
    {.name = "wc", .main = cmd_wc},
    {.name = "head", .main = cmd_head},
    {.name = "tail", .main = cmd_tail},
    {.name = "stat", .main = cmd_stat},
    {.name = "ps", .main = cmd_ps},
    {.name = "kill", .main = cmd_kill},
    {.name = "rm", .main = cmd_rm},
    {.name = "mv", .main = cmd_mv},
    {.name = "rename", .main = cmd_mv},
    {.name = "exit", .main = cmd_exit},
    {.name = 0, .main = 0}
};

static int scmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b)
    {
        a++;
        b++;
    }
    return (unsigned char) * a - (unsigned char) * b;
}

static int ulen(const char *s)
{
    int n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}

static void uputs(const char *s)
{
    sys_write(SYS_FD_STDOUT, s, ulen(s));
}

static int uwr(int fd, const char *s)
{
    return sys_write(fd, s, ulen(s));
}

__attribute__((noinline)) static void uline(const char *s)
{
    uputs(s);
    sys_write(SYS_FD_STDOUT, "\r\n", 2);
}

static int cmd_ls(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "";
    int lng = argc > 1 && scmp(argv[1], "-l") == 0 ? 1 : 0;
    if (lng != 0)
        path = argc > 2 ? argv[2] : "";
    uctx.scratch_name[7] = 0;
    for (;;)
    {
        int is_dir = 0;
        int rc = sys_readdir(path, (int)uctx.scratch_name[7], uctx.scratch_name,
                             sizeof(uctx.scratch_name), &is_dir);
        if (rc < 0)
        {
            uline("not found");
            return rc;
        }
        if (rc == 0)
            break;
        if (lng != 0)
        {
            struct sys_stat st;
            char *pathbuf = (char *)uctx.bg_stack[2] + 8;
            const char *spath = (char *)uctx.bg_stack[2] + 8;
            int pos = 0;
            if (path[0] != 0)
            {
                while (path[pos] != 0 && pos < 40)
                {
                    pathbuf[pos] = path[pos];
                    pos++;
                }
                if (pos > 0 && pathbuf[pos - 1] != '/' && pos < 55)
                    pathbuf[pos++] = '/';
                {
                    int k = 0;
                    while (uctx.scratch_name[k] != 0 && pos < 55)
                        pathbuf[pos++] = uctx.scratch_name[k++];
                }
                pathbuf[pos] = 0;
            }
            else
            {
                int k = 0;
                while (uctx.scratch_name[k] != 0)
                {
                    pathbuf[pos] = uctx.scratch_name[k];
                    pos++;
                    k++;
                }
                pathbuf[pos] = 0;
            }
            if (sys_stat(spath, &st) == 0)
            {
                if (st.is_dir != 0)
                    uputs("dir ");
                else
                {
                    put_u16(st.size);
                    sys_write(SYS_FD_STDOUT, " ", 1);
                }
            }
            uputs(uctx.scratch_name);
            if (is_dir != 0)
                uputs("/");
            sys_write(SYS_FD_STDOUT, "\r\n", 2);
        }
        else
        {
            uputs(uctx.scratch_name);
            uputs(is_dir ? "/  " : "  ");
        }
        uctx.scratch_name[7]++;
    }
    if (uctx.scratch_name[7] == 0)
        uputs("(empty)");
    if (lng == 0)
        sys_write(SYS_FD_STDOUT, "\r\n", 2);
    return 0;
}

__attribute__((noinline)) static void put_cwd(void)
{
    sys_getcwd(uctx.scratch_name, sizeof(uctx.scratch_name));
    uputs(uctx.scratch_name);
}

static int cmd_pwd(int argc, char **argv)
{
    (void)argv;
    (void)argc;
    put_cwd();
    sys_write(SYS_FD_STDOUT, "\r\n", 2);
    return 0;
}

static int cmd_cd(int argc, char **argv)
{
    int rc = sys_chdir(argc > 1 ? argv[1] : "/");
    if (rc < 0)
    {
        uline("not found");
        return rc;
    }
    return 0;
}

static int cmd_echo(int argc, char **argv)
{
    int i;
    uctx.scratch_name[0] = SYS_FD_STDOUT;
    uctx.scratch_name[6] = 1;
    if (argc > 1 && scmp(argv[1], "-n") == 0)
        uctx.scratch_name[6] = 2;
    uctx.scratch_name[3] = (char)argc;
    uctx.scratch_name[1] = 0;
    uctx.scratch_name[4] = 0;
    for (i = 1; i < argc; i++)
    {
        if (scmp(argv[i], ">") == 0)
        {
            uctx.scratch_name[1] = (char)(i + 1);
            break;
        }
    }
    if (uctx.scratch_name[1] != 0 && (int)uctx.scratch_name[1] >= argc)
    {
        uline("usage: echo");
        return -1;
    }
    if (uctx.scratch_name[1] != 0)
    {
        uctx.scratch_name[0] = (char)sys_open(argv[(int)uctx.scratch_name[1]],
                                              SYS_O_WRITE | SYS_O_CREATE | SYS_O_TRUNC);
        if ((signed char)uctx.scratch_name[0] < 0)
        {
            uline("not found");
            return (int)(signed char)uctx.scratch_name[0];
        }
    }
    for (uctx.scratch_name[2] = uctx.scratch_name[6];
            (int)uctx.scratch_name[2] < (int)uctx.scratch_name[3] &&
            (uctx.scratch_name[1] == 0 ||
             (int)uctx.scratch_name[2] < (int)uctx.scratch_name[1] - 1);
            uctx.scratch_name[2]++)
    {
        int rc = 0;
        if (uctx.scratch_name[2] > (int)uctx.scratch_name[6])
            rc = sys_write((int)uctx.scratch_name[0], " ", 1);
        if (rc >= 0)
            rc = uwr((int)uctx.scratch_name[0], argv[(int)uctx.scratch_name[2]]);
        uctx.scratch_name[4] = rc < 0 ? 1 : 0;
        if (rc < 0)
            break;
    }
    if (uctx.scratch_name[1] != 0)
    {
        sys_close((int)uctx.scratch_name[0]);
        if (uctx.scratch_name[4] != 0)
        {
            uline("not available");
            return -1;
        }
    }
    else if (uctx.scratch_name[4] != 0)
    {
        return -1;
    }
    else if (uctx.scratch_name[6] < 2)
    {
        sys_write(SYS_FD_STDOUT, "\r\n", 2);
    }
    return 0;
}

static int atoi_small(const char *s)
{
    int v = 0;
    if (s == 0)
        return 0;
    while (*s >= '0' && *s <= '9')
    {
        v = v * 10 + (*s - '0');
        if (v > 9999)
            v = 9999;
        s++;
    }
    return v;
}

__attribute__((noinline)) static void put_u16(int v)
{
    char d;
    int digit;
    int started = 0;
    if (v < 0)
        v = 0;
    if (v >= 1000)
    {
        digit = 0;
        while (v >= 1000)
        {
            digit++;
            v -= 1000;
        }
        d = (char)('0' + digit);
        sys_write(SYS_FD_STDOUT, &d, 1);
        started = 1;
    }
    digit = 0;
    while (v >= 100)
    {
        digit++;
        v -= 100;
    }
    if (digit != 0 || started != 0)
    {
        d = (char)('0' + digit);
        sys_write(SYS_FD_STDOUT, &d, 1);
        started = 1;
    }
    digit = 0;
    while (v >= 10)
    {
        digit++;
        v -= 10;
    }
    if (digit != 0 || started != 0)
    {
        d = (char)('0' + digit);
        sys_write(SYS_FD_STDOUT, &d, 1);
    }
    d = (char)('0' + v);
    sys_write(SYS_FD_STDOUT, &d, 1);
}

static int cmd_wc(int argc, char **argv)
{
    int i = 1;
    uctx.bg_stack[2][0] = 0;
    uctx.bg_stack[2][1] = 0;
    uctx.bg_stack[2][2] = 0;
    uctx.scratch_name[1] = 7;
    uctx.scratch_name[2] = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != 0)
    {
        int j;
        if (uctx.scratch_name[1] == 7)
            uctx.scratch_name[1] = 0;
        for (j = 1; argv[i][j] != 0; j++)
        {
            char f = argv[i][j];
            if (f == 'l')
                uctx.scratch_name[1] = (char)(uctx.scratch_name[1] | 1);
            else if (f == 'w')
                uctx.scratch_name[1] = (char)(uctx.scratch_name[1] | 2);
            else if (f == 'c')
                uctx.scratch_name[1] = (char)(uctx.scratch_name[1] | 4);
        }
        i++;
    }
    if (i < argc)
    {
        uctx.scratch_name[0] = (char)sys_open(argv[i], SYS_O_READ);
        if ((signed char)uctx.scratch_name[0] < 0)
        {
            uline("not found");
            return -1;
        }
    }
    else
        uctx.scratch_name[0] = SYS_FD_STDIN;
    while (sys_read((int)uctx.scratch_name[0], &uctx.scratch_name[5], 1) > 0)
    {
        char ch = uctx.scratch_name[5];
        int sp = ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' ? 1 : 0;
        uctx.bg_stack[2][0]++;
        if (ch == '\n')
            uctx.bg_stack[2][1]++;
        if (sp == 0 && uctx.scratch_name[2] != 0)
            uctx.bg_stack[2][2]++;
        uctx.scratch_name[2] = (char)sp;
    }
    if ((int)uctx.scratch_name[0] != SYS_FD_STDIN)
        sys_close((int)uctx.scratch_name[0]);
    if ((uctx.scratch_name[1] & 1) != 0)
    {
        put_u16((int)uctx.bg_stack[2][1]);
        sys_write(SYS_FD_STDOUT, " ", 1);
    }
    if ((uctx.scratch_name[1] & 2) != 0)
    {
        put_u16((int)uctx.bg_stack[2][2]);
        sys_write(SYS_FD_STDOUT, " ", 1);
    }
    if ((uctx.scratch_name[1] & 4) != 0)
    {
        put_u16((int)uctx.bg_stack[2][0]);
        sys_write(SYS_FD_STDOUT, " ", 1);
    }
    if (i < argc)
        uputs(argv[i]);
    sys_write(SYS_FD_STDOUT, "\r\n", 2);
    return 0;
}

static int cmd_head(int argc, char **argv)
{
    int i = 1;
    uctx.bg_stack[2][0] = 5;
    uctx.bg_stack[2][1] = 0;
    uctx.scratch_name[1] = 0;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != 0)
    {
        char f = argv[i][1];
        if (f == 'n' || f == 'c')
        {
            uctx.scratch_name[1] = f == 'c' ? 1 : 0;
            if (argv[i][2] != 0)
                uctx.bg_stack[2][0] = (uint32_t)atoi_small(&argv[i][2]);
            else if (i + 1 < argc)
            {
                uctx.bg_stack[2][0] = (uint32_t)atoi_small(argv[i + 1]);
                i++;
            }
            else
            {
                uline("usage: head");
                return -1;
            }
        }
        i++;
    }
    if (i < argc)
    {
        uctx.scratch_name[0] = (char)sys_open(argv[i], SYS_O_READ);
        if ((signed char)uctx.scratch_name[0] < 0)
        {
            uline("not found");
            return -1;
        }
    }
    else
        uctx.scratch_name[0] = SYS_FD_STDIN;
    while (uctx.bg_stack[2][1] < uctx.bg_stack[2][0] &&
            sys_read((int)uctx.scratch_name[0], &uctx.scratch_name[5], 1) > 0)
    {
        sys_write(SYS_FD_STDOUT, &uctx.scratch_name[5], 1);
        if (uctx.scratch_name[1] != 0)
            uctx.bg_stack[2][1]++;
        else if (uctx.scratch_name[5] == '\n')
            uctx.bg_stack[2][1]++;
    }
    if ((int)uctx.scratch_name[0] != SYS_FD_STDIN)
        sys_close((int)uctx.scratch_name[0]);
    return 0;
}

static int cmd_tail(int argc, char **argv)
{
    int i = 1;
    uctx.bg_stack[2][0] = 5;
    uctx.scratch_name[1] = 0;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != 0)
    {
        char f = argv[i][1];
        if (f == 'n' || f == 'c')
        {
            uctx.scratch_name[1] = f == 'c' ? 1 : 0;
            if (argv[i][2] != 0)
                uctx.bg_stack[2][0] = (uint32_t)atoi_small(&argv[i][2]);
            else if (i + 1 < argc)
            {
                uctx.bg_stack[2][0] = (uint32_t)atoi_small(argv[i + 1]);
                i++;
            }
            else
            {
                uline("usage: tail");
                return -1;
            }
        }
        i++;
    }
    if (i < argc)
    {
        int fd;
        uctx.scratch_name[0] = (char)sys_open(argv[i], SYS_O_READ);
        if ((signed char)uctx.scratch_name[0] < 0)
        {
            uline("not found");
            return -1;
        }
        fd = (int)uctx.scratch_name[0];
        if (uctx.bg_stack[2][0] == 0)
        {
            sys_close(fd);
            return 0;
        }
        if (uctx.scratch_name[1] != 0)
        {
            int size = sys_lseek(fd, 0, SYS_SEEK_END);
            int skip = size - (int)uctx.bg_stack[2][0];
            if (skip < 0)
                skip = 0;
            sys_lseek(fd, skip, SYS_SEEK_SET);
        }
        else
        {
            int total = 0;
            int shown;
            while (sys_read(fd, &uctx.scratch_name[5], 1) > 0)
            {
                if (uctx.scratch_name[5] == '\n')
                    total++;
            }
            sys_lseek(fd, 0, SYS_SEEK_SET);
            shown = total - (int)uctx.bg_stack[2][0];
            if (shown < 0)
                shown = 0;
            while (shown > 0 && sys_read(fd, &uctx.scratch_name[5], 1) > 0)
            {
                if (uctx.scratch_name[5] == '\n')
                    shown--;
            }
        }
        while (sys_read(fd, &uctx.scratch_name[5], 1) > 0)
            sys_write(SYS_FD_STDOUT, &uctx.scratch_name[5], 1);
        sys_close(fd);
        return 0;
    }
    {
        uint8_t *ring = (uint8_t *)uctx.bg_stack[1];
        int total = 0;
        int avail;
        int start;
        int k;
        while (sys_read(SYS_FD_STDIN, &uctx.scratch_name[5], 1) > 0)
        {
            ring[total & 63] = (uint8_t)uctx.scratch_name[5];
            total++;
        }
        if (uctx.bg_stack[2][0] == 0)
            return 0;
        avail = total > 64 ? 64 : total;
        if (uctx.scratch_name[1] != 0)
        {
            start = total - ((int)uctx.bg_stack[2][0] < avail ? (int)uctx.bg_stack[2][0] : avail);
        }
        else
        {
            int count = 0;
            int p = total - 1;
            start = total - avail;
            if (p >= 0 && ring[p & 63] == '\n')
                p--;
            while (p >= total - avail)
            {
                if (ring[p & 63] == '\n')
                {
                    count++;
                    if (count >= (int)uctx.bg_stack[2][0])
                    {
                        start = p + 1;
                        break;
                    }
                }
                p--;
            }
        }
        for (k = start; k < total; k++)
        {
            uctx.scratch_name[5] = (char)ring[k & 63];
            sys_write(SYS_FD_STDOUT, &uctx.scratch_name[5], 1);
        }
    }
    return 0;
}

static int cmd_stat(int argc, char **argv)
{
    struct sys_stat st;
    int rc;
    if (argc < 2)
    {
        uline("usage: stat");
        return -1;
    }
    rc = sys_stat(argv[1], &st);
    if (rc < 0)
    {
        uline("not found");
        return rc;
    }
    if (st.is_dir != 0)
        uputs("dir ");
    else
    {
        uputs("size=");
        put_u16(st.size);
        sys_write(SYS_FD_STDOUT, " ", 1);
    }
    uputs(argv[1]);
    sys_write(SYS_FD_STDOUT, "\r\n", 2);
    return 0;
}

static int cmd_ps(int argc, char **argv)
{
    int i;
    (void)argc;
    (void)argv;
    for (i = 0; i < 4; i++)
    {
        char line[20];
        if (sys_ps_line(i, line, sizeof(line)) > 0)
        {
            sys_write(SYS_FD_STDOUT, line, ulen(line));
            sys_write(SYS_FD_STDOUT, "\r\n", 2);
        }
    }
    return 0;
}

static int cmd_kill(int argc, char **argv)
{
    int rc;
    if (argc < 3)
    {
        uline("usage: kill");
        return -1;
    }
    rc = sys_kill(atoi_small(argv[1]), atoi_small(argv[2]));
    if (rc < 0)
        uline("not found");
    return rc;
}

static int cmd_rm(int argc, char **argv)
{
    int rc;
    if (argc < 2)
    {
        uline("usage: rm");
        return -1;
    }
    rc = sys_remove(argv[1]);
    if (rc == -EBUSY)
        uline("busy");
    else if (rc < 0)
        uline("not found");
    return rc;
}

static int cmd_mv(int argc, char **argv)
{
    int rc;
    if (argc < 3)
    {
        uline("usage: mv");
        return -1;
    }
    rc = sys_rename(argv[1], argv[2]);
    if (rc < 0)
        uline(rc == -EEXIST ? "exists" : "not found");
    return rc;
}

static int cmd_exit(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    sys_exit(0);
    return 0;
}

static int cmd_cp(int argc, char **argv)
{
    if (argc < 3)
    {
        uline("usage: cp");
        return -1;
    }
    uctx.scratch_name[0] = (char)sys_open(argv[1], SYS_O_READ);
    if ((signed char)uctx.scratch_name[0] < 0)
    {
        uline("not found");
        return -1;
    }
    uctx.scratch_name[1] = (char)sys_open(argv[2],
                                          SYS_O_WRITE | SYS_O_CREATE | SYS_O_TRUNC);
    if ((signed char)uctx.scratch_name[1] < 0)
    {
        sys_close((int)uctx.scratch_name[0]);
        uline("not available");
        return -1;
    }
    while (sys_read((int)uctx.scratch_name[0], &uctx.scratch_name[5], 1) > 0)
        sys_write((int)uctx.scratch_name[1], &uctx.scratch_name[5], 1);
    sys_close((int)uctx.scratch_name[1]);
    sys_close((int)uctx.scratch_name[0]);
    return 0;
}

static int cmd_cat(int argc, char **argv)
{
    uctx.scratch_name[3] = (char)argc;
    uctx.scratch_name[1] = 0;
    uctx.scratch_name[4] = 1;
    if (argc > 1 && scmp(argv[1], "-n") == 0)
    {
        uctx.scratch_name[1] = 1;
        uctx.scratch_name[4] = 2;
    }
    uctx.scratch_name[6] = 1;
    uctx.bg_stack[2][0] = 0;
    if ((int)uctx.scratch_name[4] >= argc)
    {
        if (sys_redirect(SYS_FD_STDIN, SYS_REDIRECT_QUERY) == SYS_REDIRECT_PIPE)
        {
            while (sys_read(SYS_FD_STDIN, &uctx.scratch_name[5], 1) > 0)
            {
                if (uctx.scratch_name[1] != 0 && uctx.scratch_name[6] != 0)
                {
                    uctx.bg_stack[2][0]++;
                    put_u16((int)uctx.bg_stack[2][0]);
                    sys_write(SYS_FD_STDOUT, "\t", 1);
                    uctx.scratch_name[6] = 0;
                }
                sys_write(SYS_FD_STDOUT, &uctx.scratch_name[5], 1);
                if (uctx.scratch_name[1] != 0 && uctx.scratch_name[5] == '\n')
                    uctx.scratch_name[6] = 1;
            }
            return 0;
        }
        uline("usage: cat");
        return -1;
    }
    for (uctx.scratch_name[2] = uctx.scratch_name[4];
            (int)uctx.scratch_name[2] < (int)uctx.scratch_name[3];
            uctx.scratch_name[2]++)
    {
        if (scmp(argv[(int)uctx.scratch_name[2]], "<") == 0)
        {
            if ((int)uctx.scratch_name[2] + 1 >= (int)uctx.scratch_name[3])
            {
                uline("usage: cat");
                return -1;
            }
            uctx.scratch_name[2]++;
        }
        uctx.scratch_name[0] = (char)sys_open(argv[(int)uctx.scratch_name[2]], SYS_O_READ);
        if ((signed char)uctx.scratch_name[0] < 0)
        {
            uline("not found");
            continue;
        }
        while (sys_read((int)uctx.scratch_name[0], &uctx.scratch_name[5], 1) > 0)
        {
            if (uctx.scratch_name[1] != 0 && uctx.scratch_name[6] != 0)
            {
                uctx.bg_stack[2][0]++;
                put_u16((int)uctx.bg_stack[2][0]);
                sys_write(SYS_FD_STDOUT, "\t", 1);
                uctx.scratch_name[6] = 0;
            }
            sys_write(SYS_FD_STDOUT, &uctx.scratch_name[5], 1);
            if (uctx.scratch_name[1] != 0 && uctx.scratch_name[5] == '\n')
                uctx.scratch_name[6] = 1;
        }
        sys_close((int)uctx.scratch_name[0]);
        sys_write(SYS_FD_STDOUT, "\r\n", 2);
    }
    return 0;
}

__attribute__((noinline)) static void print_prompt(void)
{
    uputs("root@rv32nix:");
    put_cwd();
    uputs("# ");
}

__attribute__((noinline)) static int split_line(char *line, char **argv)
{
    int argc = 0;
    char *p = line;
    while (*p != '\0')
    {
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '\0')
            break;
        if (argc >= SHELL_MAX_ARGS - 1)
            break;
        argv[argc++] = p;
        while (*p != '\0' && *p != ' ' && *p != '\t')
            p++;
        if (*p != '\0')
            *p++ = '\0';
    }
    argv[argc] = 0;
    return argc;
}

static int run_one(int argc, char **argv)
{
    int i;
    for (i = 0; applets[i].name != 0; i++)
    {
        if (scmp(argv[0], applets[i].name) == 0)
            return applets[i].main(argc, argv);
    }
    uline("invalid op");
    return -1;
}

__attribute__((noinline)) static void run_pipeline(void)
{
    char *saved;
    uctx.pl_argc = 0;
    while (uctx.shell_argv[uctx.pl_argc] != 0)
        uctx.pl_argc++;
    uctx.pl_start = 0;
    for (uctx.pl_idx = 0; uctx.pl_idx <= uctx.pl_argc; uctx.pl_idx++)
    {
        if (uctx.pl_idx == uctx.pl_argc || scmp(uctx.shell_argv[uctx.pl_idx], "|") == 0)
        {
            saved = uctx.shell_argv[uctx.pl_idx];
            uctx.shell_argv[uctx.pl_idx] = 0;
            if (uctx.pl_start > 0)
                sys_redirect(SYS_FD_STDIN, SYS_REDIRECT_PIPE);
            if (uctx.pl_idx < uctx.pl_argc)
                sys_redirect(SYS_FD_STDOUT, SYS_REDIRECT_PIPE);
            if (uctx.pl_idx > uctx.pl_start)
                run_one(uctx.pl_idx - uctx.pl_start, &uctx.shell_argv[uctx.pl_start]);
            if (uctx.pl_idx < uctx.pl_argc)
                sys_redirect(SYS_FD_STDOUT, SYS_REDIRECT_CONSOLE);
            if (uctx.pl_start > 0)
                sys_redirect(SYS_FD_STDIN, SYS_REDIRECT_CONSOLE);
            uctx.shell_argv[uctx.pl_idx] = saved;
            uctx.pl_start = (uint8_t)(uctx.pl_idx + 1u);
        }
    }
}

__attribute__((noinline)) static void run_command(int argc, char **argv)
{
    int i = 0;
    (void)argc;
    (void)argv;
    while (uctx.shell_argv[i] != 0)
    {
        if (scmp(uctx.shell_argv[i], "|") == 0)
        {
            run_pipeline();
            return;
        }
        i++;
    }
    run_one(i, uctx.shell_argv);
}

void userland_run(void)
{
    uctx.input_len = 0;
    uctx.esc = 0;
    uline("\n--- rv32nix v1.0 (RV32E+Zicsr) ---");
    uline("Applets: ls pwd cd echo cat cp wc head tail stat ps kill rm mv rename exit");
    print_prompt();
    for (;;)
    {
        int c;
        if (sys_read(SYS_FD_STDIN, &uctx.scratch_name[6], 1) <= 0)
            continue;
        c = (unsigned char)uctx.scratch_name[6];
        if (uctx.esc == 1)
        {
            uctx.esc = c == '[' || c == 'O' ? 2 : 0;
            continue;
        }
        if (uctx.esc == 2)
        {
            if (c == 27)
                uctx.esc = 1;
            else if ((unsigned)(c - 0x40) < 0x3F)
                uctx.esc = 0;
            continue;
        }
        if (c == 27)
        {
            uctx.esc = 1;
        }
        else if (c == '\r' || c == '\n')
        {
            sys_write(SYS_FD_STDOUT, "\r\n", 2);
            uctx.input_buffer[uctx.input_len] = '\0';
            if (uctx.input_len > 0)
            {
                int argc = split_line(uctx.input_buffer, uctx.shell_argv);
                if (argc > 0)
                    run_command(argc, uctx.shell_argv);
                uctx.input_len = 0;
            }
            print_prompt();
        }
        else if (c == 8 || c == 127)
        {
            if (uctx.input_len > 0)
            {
                uctx.input_len--;
                uctx.input_buffer[uctx.input_len] = '\0';
                uputs("\b \b");
            }
        }
        else if (((unsigned)(c - 32) < 95 || c == '\t') && uctx.input_len < INPUT_LEN - 1)
        {
            uctx.input_buffer[uctx.input_len++] = uctx.scratch_name[6];
            sys_write(SYS_FD_STDOUT, &uctx.scratch_name[6], 1);
        }
    }
}
