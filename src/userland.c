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

static const struct applet applets[] =
{
    {.name = "ls", .main = cmd_ls},
    {.name = "pwd", .main = cmd_pwd},
    {.name = "cd", .main = cmd_cd},
    {.name = "echo", .main = cmd_echo},
    {.name = "cat", .main = cmd_cat},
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

static __attribute__((always_inline)) inline void uputs(const char *s)
{
    sys_write(SYS_FD_STDOUT, s, ulen(s));
}

static __attribute__((always_inline)) inline int uwr(int fd, const char *s)
{
    return sys_write(fd, s, ulen(s));
}

static __attribute__((always_inline)) inline void uline(const char *s)
{
    uputs(s);
    sys_write(SYS_FD_STDOUT, "\r\n", 2);
}

static int cmd_ls(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "";
    char *name = uctx.scratch_name;
    int index = 0, found = 0;
    for (;;)
    {
        int is_dir = 0;
        int rc = sys_readdir(path, index, name, sizeof(uctx.scratch_name), &is_dir);
        if (rc < 0)
        {
            uline("not found");
            return rc;
        }
        if (rc == 0)
            break;
        uputs(name);
        uputs(is_dir ? "/  " : "  ");
        found = 1;
        index++;
    }
    if (!found)
        uputs("(empty)");
    sys_write(SYS_FD_STDOUT, "\r\n", 2);
    return 0;
}

static void put_cwd(void)
{
    sys_getcwd(uctx.scratch_name, sizeof(uctx.scratch_name));
    uputs(uctx.scratch_name);
}

static int cmd_pwd(int argc, char **argv)
{
    (void)argc;
    (void)argv;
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
    int i, redir = -1, fd, rc = 0;
    for (i = 1; i < argc; i++)
    {
        if (scmp(argv[i], ">") == 0)
        {
            redir = i;
            break;
        }
    }
    if (redir >= 0 && redir + 1 >= argc)
    {
        uline("usage: echo");
        return -1;
    }
    fd = SYS_FD_STDOUT;
    if (redir >= 0)
    {
        fd = sys_open(argv[redir + 1], SYS_O_WRITE | SYS_O_CREATE | SYS_O_TRUNC);
        if (fd < 0)
        {
            uline("not found");
            return fd;
        }
    }
    for (i = 1; i < argc && (redir < 0 || i < redir); i++)
    {
        if (i > 1)
            rc = sys_write(fd, " ", 1);
        if (rc >= 0)
            rc = uwr(fd, argv[i]);
        if (rc < 0)
            break;
    }
    if (redir >= 0)
    {
        sys_close(fd);
        if (rc < 0)
        {
            uline("not available");
            return rc;
        }
    }
    else if (rc < 0)
    {
        return rc;
    }
    else
    {
        sys_write(SYS_FD_STDOUT, "\r\n", 2);
    }
    return 0;
}

static int cmd_cat(int argc, char **argv)
{
    int i;
    if (argc < 2)
    {
        uline("usage: cat");
        return -1;
    }
    for (i = 1; i < argc; i++)
    {
        const char *path = argv[i];
        char ch;
        int fd;
        if (scmp(path, "<") == 0)
        {
            if (i + 1 >= argc)
            {
                uline("usage: cat");
                return -1;
            }
            path = argv[++i];
        }
        fd = sys_open(path, SYS_O_READ);
        if (fd < 0)
        {
            uline("not found");
            continue;
        }
        while (sys_read(fd, &ch, 1) > 0)
            sys_write(SYS_FD_STDOUT, &ch, 1);
        sys_close(fd);
        sys_write(SYS_FD_STDOUT, "\r\n", 2);
    }
    return 0;
}

static void print_prompt(void)
{
    uputs("root@rv32nix:");
    put_cwd();
    uputs("# ");
}

static int split_line(char *line, char **argv)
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

static void run_command(int argc, char **argv)
{
    int i;
    for (i = 0; applets[i].name != 0; i++)
    {
        if (scmp(argv[0], applets[i].name) == 0)
        {
            applets[i].main(argc, argv);
            return;
        }
    }
    uline("invalid op");
}

void userland_run(void)
{
    int input_len = 0;
    char **argv = uctx.shell_argv;
    uline("\n--- rv32nix v1.0 (RV32E+Zicsr) ---");
    uline("Applets: ls pwd cd echo cat");
    print_prompt();
    for (;;)
    {
        char ch;
        int c;
        if (sys_read(SYS_FD_STDIN, &ch, 1) <= 0)
            continue;
        c = (unsigned char)ch;
        if (c == '\r' || c == '\n')
        {
            sys_write(SYS_FD_STDOUT, "\r\n", 2);
            uctx.input_buffer[input_len] = '\0';
            if (input_len > 0)
            {
                int argc = split_line(uctx.input_buffer, argv);
                if (argc > 0)
                    run_command(argc, argv);
                input_len = 0;
            }
            print_prompt();
        }
        else if (c == 8 || c == 127)
        {
            if (input_len > 0)
            {
                input_len--;
                uctx.input_buffer[input_len] = '\0';
                uputs("\b \b");
            }
        }
        else if (input_len < INPUT_LEN - 1)
        {
            uctx.input_buffer[input_len++] = ch;
            sys_write(SYS_FD_STDOUT, &ch, 1);
        }
    }
}
