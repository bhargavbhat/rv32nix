#include "syscall.h"
#include "userland.h"

enum
{
    SHELL_MAX_ARGS = 8,
    INPUT_LEN = 32,
    LINE_LEN = 32,
    NAME_LEN = 8
};

typedef int (*applet_fn)(int argc, char **argv);

struct applet
{
    const char *name;
    applet_fn main;
};

static char input_buffer[INPUT_LEN];

static int cmd_ls(int argc, char **argv);
static int cmd_pwd(int argc, char **argv);
static int cmd_cd(int argc, char **argv);
static int cmd_echo(int argc, char **argv);
static int cmd_cat(int argc, char **argv);

static const struct applet applets[] =
{
    {"ls", cmd_ls}, {"pwd", cmd_pwd}, {"cd", cmd_cd},
    {"echo", cmd_echo}, {"cat", cmd_cat}, {0, 0}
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

static void uline(const char *s)
{
    uputs(s);
    sys_write(SYS_FD_STDOUT, "\r\n", 2);
}

static int cmd_ls(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "";
    char name[NAME_LEN];
    int index = 0, found = 0;
    for (;;)
    {
        int is_dir = 0;
        int rc = sys_readdir(path, index, name, sizeof(name), &is_dir);
        if (rc < 0)
        {
            uline("No such directory.");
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

static int cmd_pwd(int argc, char **argv)
{
    char dir[SYS_PATH_LEN];
    (void)argc;
    (void)argv;
    sys_getcwd(dir, sizeof(dir));
    uline(dir);
    return 0;
}

static int cmd_cd(int argc, char **argv)
{
    int rc = sys_chdir(argc > 1 ? argv[1] : "/");
    if (rc < 0)
    {
        uline("No such directory.");
        return rc;
    }
    return 0;
}

static int cmd_echo(int argc, char **argv)
{
    char text[LINE_LEN];
    int i, redir = -1, len = 0, fd;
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
        uline("Usage: echo <text> > <file>");
        return -1;
    }
    for (i = 1; i < argc && (redir < 0 || i < redir); i++)
    {
        const char *s = argv[i];
        if (i > 1 && len < LINE_LEN - 1)
            text[len++] = ' ';
        while (*s != '\0' && len < LINE_LEN - 1)
            text[len++] = *s++;
    }
    text[len] = '\0';
    if (redir < 0)
    {
        uline(text);
        return 0;
    }
    fd = sys_open(argv[redir + 1], SYS_O_WRITE | SYS_O_CREATE);
    if (fd < 0)
    {
        uline("File not found.");
        return fd;
    }
    i = sys_write(fd, text, len);
    sys_close(fd);
    if (i < 0)
    {
        uline("No space.");
        return i;
    }
    return 0;
}

static int cmd_cat(int argc, char **argv)
{
    int i;
    if (argc < 2)
    {
        uline("Usage: cat <file>");
        return -1;
    }
    for (i = 1; i < argc; i++)
    {
        const char *path = argv[i];
        char buf[16];
        int fd, n;
        if (scmp(path, "<") == 0)
        {
            if (i + 1 >= argc)
            {
                uline("Usage: cat <file>");
                return -1;
            }
            path = argv[++i];
        }
        fd = sys_open(path, SYS_O_READ);
        if (fd < 0)
        {
            uline("File not found.");
            continue;
        }
        while ((n = sys_read(fd, buf, sizeof(buf))) > 0)
            sys_write(SYS_FD_STDOUT, buf, n);
        sys_close(fd);
        sys_write(SYS_FD_STDOUT, "\r\n", 2);
    }
    return 0;
}

static void print_prompt(void)
{
    char dir[SYS_PATH_LEN];
    sys_getcwd(dir, sizeof(dir));
    uputs("root@rv32nix:");
    uputs(dir);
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
    uline("Unknown command.");
}

void userland_run(void)
{
    int input_len = 0;
    char *argv[SHELL_MAX_ARGS];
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
            input_buffer[input_len] = '\0';
            if (input_len > 0)
            {
                int argc = split_line(input_buffer, argv);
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
                input_buffer[input_len] = '\0';
                uputs("\b \b");
            }
        }
        else if (input_len < INPUT_LEN - 1)
        {
            input_buffer[input_len++] = ch;
            sys_write(SYS_FD_STDOUT, &ch, 1);
        }
    }
}
