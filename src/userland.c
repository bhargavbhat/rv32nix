#include "syscall.h"
#include "userland.h"
#include "applets.h"
#include "uapi.h"

struct uctx uctx __attribute__((section(".ubss")));

static const char applet_names[] =
    "ls\0pwd\0cd\0echo\0cat\0cp\0wc\0head\0tail\0stat\0ps\0kill\0rm\0mv\0rename\0touch\0clear\0od\0hexdump\0dd\0grep\0exit\0";

static const uint8_t applet_off[] =
{
    0, 3, 7, 10, 15, 19, 22, 25, 30, 35, 40, 43, 48, 51, 54, 61, 67, 73, 76, 84, 87, 92
};

static const applet_fn applet_mains[] =
{
    applet_ls, applet_pwd, applet_cd, applet_echo, applet_cat, applet_cp, applet_wc, applet_head, applet_tail, applet_stat, applet_ps, applet_kill, applet_rm, applet_mv, applet_mv, applet_touch, applet_clear, applet_od, applet_od, applet_dd, applet_grep, applet_exit
};

enum
{
    APPLET_COUNT = (int)(sizeof(applet_mains) / sizeof(applet_mains[0]))
};


static const char *const u_diag_text[] =
{
    "not found",
    "not available",
    "busy",
    "exists",
    "invalid op"
};

int scmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b)
    {
        a++;
        b++;
    }
    return (unsigned char) * a - (unsigned char) * b;
}


char *u_arg(int index)
{
    if (index < 0 || index >= (int)uctx.cmd_argc)
        return 0;
    return &uctx.input_buffer[uctx.arg_off[index]];
}


static void uraw_write(const char *s, int len)
{
    sys_write(SYS_FD_STDOUT, s, len);
}

static void uraw_newline(void)
{
    uraw_write("\r\n", 2);
}

static void uraw_line(const char *s)
{
    uraw_write(s, ulen(s));
    uraw_newline();
}

void u_error(enum u_diag diag)
{
    uraw_line(u_diag_text[diag]);
}

static void uline(const char *s)
{
    uraw_line(s);
}

void uusage(const char *cmd)
{
    uraw_write("usage: ", 7);
    if (cmd != 0)
        uraw_write(cmd, ulen(cmd));
    uraw_newline();
}

int uin_read(char *buf, int len)
{
    if (uctx.in_fd == UFD_RING)
    {
        int bank = (int)uctx.in_ring;
        uint8_t *ring = uctx.pipe_ring[bank];
        int n = 0;
        while (n < len && uctx.ring_pos[bank] < uctx.ring_len[bank])
            buf[n++] = (char)ring[uctx.ring_pos[bank]++];
        return n;
    }
    return sys_read((int)uctx.in_fd, buf, len);
}

int uout_write(const char *buf, int len)
{
    if (uctx.out_fd == UFD_RING)
    {
        int bank = (int)uctx.out_ring;
        uint8_t *ring = uctx.pipe_ring[bank];
        int n = 0;
        while (n < len && uctx.ring_len[bank] < (uint8_t)PIPE_BYTES)
            ring[uctx.ring_len[bank]++] = (uint8_t)buf[n++];
        return n;
    }
    return sys_write((int)uctx.out_fd, buf, len);
}

int u_read_byte(int fd, char *ch)
{
    return fd < 0 ? uin_read(ch, 1) : sys_read(fd, ch, 1);
}

void uputs(const char *s)
{
    uout_write(s, ulen(s));
}

int unewline(void)
{
    return uout_write("\r\n", 2);
}

void uspace(void)
{
    uout_write(" ", 1);
}



























__attribute__((noinline)) static void print_prompt(void)
{
    uputs("root@rv32nix:");
    sys_getcwd((char *)uctx.tool.buf, NAME_LEN);
    uputs((char *)uctx.tool.buf);
    uputs("# ");
}

__attribute__((noinline)) static void print_banner(void)
{
    int i;
    uline("--- rv32nix v1.0 ---");
    uraw_write("Applets:", 8);
    for (i = 0; i < APPLET_COUNT; i++)
    {
        const char *name = &applet_names[applet_off[i]];
        uraw_write(" ", 1);
        uraw_write(name, ulen(name));
    }
    uraw_newline();
}

__attribute__((noinline)) static int run_one(int argc)
{
    int i;
    for (i = 0; i < APPLET_COUNT; i++)
    {
        if (scmp(u_arg(0), &applet_names[applet_off[i]]) == 0)
            return applet_mains[i](argc);
    }
    u_error(U_DIAG_INVALID_OP);
    return -1;
}

enum
{
    LEX_END = 0,
    LEX_WORD = 1,
    LEX_IN = 2,
    LEX_OUT = 3,
    LEX_APPEND = 4,
    LEX_PIPE = 5,
    LEX_SEMI = 6,
    LEX_ERR = 7
};

static char *u_token(char **pp)
{
    char *p = *pp;
    char *s;
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '\0')
    {
        *pp = p;
        return 0;
    }
    s = p;
    while (*p != '\0' && *p != ' ' && *p != '\t')
        p++;
    if (*p != '\0')
    {
        *p = '\0';
        p++;
    }
    *pp = p;
    return s;
}

__attribute__((noinline)) static void parse_stage(void)
{
    char *p = &uctx.input_buffer[uctx.input_len];
    char *tok;
    int argc = 0;
    int delim = LEX_END;
    uctx.in_fd = UFD_NONE;
    uctx.out_fd = UFD_NONE;
    for (;;)
    {
        int op = LEX_WORD;
        tok = u_token(&p);
        if (tok == 0)
        {
            delim = LEX_END;
            break;
        }
        if (tok[1] == 0)
        {
            switch (tok[0])
            {
            case '<':
                op = LEX_IN;
                break;
            case '>':
                op = LEX_OUT;
                break;
            case '|':
                op = LEX_PIPE;
                break;
            case ';':
                op = LEX_SEMI;
                break;
            default:
                break;
            }
        }
        else if (tok[0] == '>' && tok[1] == '>' && tok[2] == 0)
            op = LEX_APPEND;
        if (op == LEX_WORD)
        {
            if (argc < SHELL_MAX_ARGS)
            {
                uctx.arg_off[argc] = (uint8_t)(tok - uctx.input_buffer);
                argc++;
            }
        }
        else if (op >= LEX_IN && op <= LEX_APPEND)
        {
            char *fname = u_token(&p);
            int fd;
            int flags;
            if (fname == 0 || fname[0] == '<' || fname[0] == '>' ||
                    fname[0] == '|' || fname[0] == ';')
            {
                uusage(argc > 0 ? &uctx.input_buffer[uctx.arg_off[0]] : 0);
                delim = LEX_ERR;
                break;
            }
            flags = op == LEX_IN ? SYS_O_READ :
                    (op == LEX_OUT ? (SYS_O_WRITE | SYS_O_CREATE | SYS_O_TRUNC) :
                     (SYS_O_WRITE | SYS_O_CREATE | SYS_O_APPEND));
            fd = sys_open(fname, flags);
            if (fd < 0)
            {
                u_error(U_DIAG_NOT_FOUND);
                delim = LEX_ERR;
                break;
            }
            {
                uint8_t *slot = op == LEX_IN ? &uctx.in_fd : &uctx.out_fd;
                if (*slot >= SYS_FD_FIRST)
                    sys_close((int)*slot);
                *slot = (uint8_t)fd;
            }
        }
        else
        {
            delim = op;
            break;
        }
    }
    uctx.input_len = (uint8_t)(p - uctx.input_buffer);
    uctx.cmd_argc = (uint8_t)argc;
    uctx.cmd_delim = (uint8_t)delim;
}

static void close_redirs(void)
{
    int i;
    for (i = 0; i < 2; i++)
    {
        uint8_t fd = i == 0 ? uctx.in_fd : uctx.out_fd;
        if ((unsigned int)(fd - SYS_FD_FIRST) < (unsigned int)CFG_MAX_FDS)
            sys_close((int)fd);
    }
}

static void stage_prepare(void)
{
    uctx.esc = 0;
    if (uctx.in_fd == UFD_NONE)
    {
        if (uctx.cmd_stage == 0)
            uctx.in_fd = SYS_FD_STDIN;
        else
        {
            uctx.in_fd = UFD_RING;
            uctx.in_ring = (uint8_t)((uctx.cmd_stage - 1u) & 1u);
        }
    }
    if (uctx.out_fd == UFD_NONE)
    {
        if (uctx.cmd_delim == LEX_PIPE)
        {
            uctx.out_fd = UFD_RING;
            uctx.out_ring = (uint8_t)(uctx.cmd_stage & 1u);
            uctx.ring_len[uctx.out_ring] = 0;
        }
        else
            uctx.out_fd = SYS_FD_STDOUT;
    }
    else if (uctx.cmd_delim == LEX_PIPE)
        uctx.ring_len[(uint8_t)(uctx.cmd_stage & 1u)] = 0;
    if (uctx.in_fd == UFD_RING)
        uctx.ring_pos[uctx.in_ring] = 0;
}

static void stage_cleanup(void)
{
    close_redirs();
    uctx.in_fd = SYS_FD_STDIN;
    uctx.out_fd = SYS_FD_STDOUT;
}

__attribute__((noinline)) static void shell_reset(void)
{
    uctx.input_len = 0;
    uctx.esc = 0;
    uctx.in_fd = SYS_FD_STDIN;
    uctx.out_fd = SYS_FD_STDOUT;
    uctx.ring_pos[0] = 0;
    uctx.ring_pos[1] = 0;
    uctx.ring_len[0] = 0;
    uctx.ring_len[1] = 0;
}

__attribute__((noinline)) static void run_line(void)
{
    uctx.cmd_stage = 0;
    for (;;)
    {
        parse_stage();
        if (uctx.cmd_delim == LEX_ERR)
        {
            close_redirs();
            break;
        }
        if (uctx.cmd_argc > 0)
        {
            stage_prepare();
            run_one((int)uctx.cmd_argc);
            stage_cleanup();
        }
        else
            close_redirs();
        if (uctx.cmd_delim == LEX_PIPE)
        {
            if (uctx.cmd_argc == 0)
                uctx.ring_len[(uint8_t)(uctx.cmd_stage & 1u)] = 0;
            uctx.cmd_stage++;
        }
        else
        {
            uctx.cmd_stage = 0;
            uctx.ring_len[0] = 0;
            uctx.ring_len[1] = 0;
            if (uctx.cmd_delim == LEX_END)
                break;
        }
    }
    shell_reset();
}

__attribute__((noinline)) static int shell_getc(void)
{
    return sys_read(SYS_FD_STDIN, &uctx.num_buf[0], 1);
}

void userland_run(void)
{
    shell_reset();
    print_banner();
    print_prompt();
    for (;;)
    {
        int c;
        if (shell_getc() <= 0)
            continue;
        c = (unsigned char)uctx.num_buf[0];
        if (uctx.esc != 0)
        {
            uctx.esc = uctx.esc == 1 && (c == '[' || c == 'O') ? 2 : 0;
            continue;
        }
        if (c == 27)
        {
            uctx.esc = 1;
            continue;
        }
        if (c == '\r' || c == '\n')
        {
            uraw_newline();
            uctx.input_buffer[uctx.input_len] = '\0';
            if (uctx.input_len > 0)
            {
                uctx.input_len = 0;
                run_line();
            }
            shell_reset();
            print_prompt();
        }
        else if (c == 8 || c == 127)
        {
            if (uctx.input_len > 0)
            {
                uctx.input_len--;
                uctx.input_buffer[uctx.input_len] = '\0';
                uraw_write("\b \b", 3);
            }
        }
        else if (((unsigned)(c - 32) < 95 || c == '\t') && uctx.input_len < INPUT_LEN - 1)
        {
            uctx.input_buffer[uctx.input_len++] = (char)c;
            uraw_write(&uctx.num_buf[0], 1);
        }
    }
}
