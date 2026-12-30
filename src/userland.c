#include "syscall.h"
#include "userland.h"
#include "applets.h"
#include "uapi.h"

struct uctx uctx __attribute__((section(".ubss")));

static const char applet_names[] =
    "echo\0cd\0pwd\0ls\0cat\0cp\0rm\0mv\0mkdir\0rmdir\0mount\0umount\0ps\0kill\0";

int ulen(const char *s)
{
    int n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}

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
    if ((unsigned int)index >= (unsigned int)uctx.cmd_argc)
        return 0;
    return &uctx.input_buffer[uctx.arg_off[index]];
}

static void uraw_write(const char *s, int len)
{
    sys_write(SYS_FD_STDOUT, s, len);
}

void u_error(int rc)
{
    char buf[6];
    int code = rc < 0 ? -rc : rc;
    (void)udec(1000 + code, buf);
    buf[0] = 'E';
    buf[4] = '\r';
    buf[5] = '\n';
    uraw_write(buf, 6);
}

int uout_write(const char *buf, int len)
{
    if (uctx.out_fd == UFD_RING)
    {
        int bank = (int)(uctx.cmd_stage & 1u);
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
    if (fd >= 0)
        return sys_read(fd, ch, 1);
    if (uctx.in_fd == UFD_RING)
    {
        int bank = (int)((uctx.cmd_stage - 1u) & 1u);
        if (uctx.ring_pos[bank] < uctx.ring_len[bank])
        {
            *ch = (char)uctx.pipe_ring[bank][uctx.ring_pos[bank]++];
            return 1;
        }
        return 0;
    }
    return sys_read((int)uctx.in_fd, ch, 1);
}

int uputs(const char *s)
{
    return uout_write(s, ulen(s));
}

int unewline(void)
{
    return uout_write("\r\n", 2);
}

void uspace(void)
{
    uout_write(" ", 1);
}

static void print_prompt(void)
{
    uputs("#");
}

static int run_one(int argc)
{
    const char *name = applet_names;
    int i;
    for (i = 0; i < UBOX_COUNT; i++)
    {
        if (scmp(u_arg(0), name) == 0)
            return ubox_main(i, argc);
        name += ulen(name) + 1;
    }
    u_error(-ENOENT);
    return -1;
}

enum
{
    LEX_END = 0,
    LEX_WORD = 1,
    LEX_IN = 2,
    LEX_OUT = 3,
    LEX_PIPE = 4,
    LEX_ERR = 5
};

static char *u_token(char **pp)
{
    char *p = *pp;
    char *s;
    while (*p == ' ')
        p++;
    if (*p == '\0')
    {
        *pp = p;
        return 0;
    }
    s = p;
    while (*p != '\0' && *p != ' ')
        p++;
    if (*p != '\0')
    {
        *p = '\0';
        p++;
    }
    *pp = p;
    return s;
}

static void parse_stage(void)
{
    char *p = &uctx.input_buffer[uctx.input_len];
    char *tok;
    uctx.cmd_argc = 0;
    uctx.cmd_delim = LEX_END;
    uctx.in_fd = UFD_NONE;
    uctx.out_fd = UFD_NONE;
    for (;;)
    {
        tok = u_token(&p);
        if (tok == 0)
            break;
        if ((tok[1] == 0 && (tok[0] == '<' || tok[0] == '>' ||
                             tok[0] == '|')) ||
                (tok[0] == '>' && tok[1] == '>' && tok[2] == 0))
        {
            char op = tok[0];
            int append = tok[1] == '>';
            char *fname;
            int fd;
            if (op == '|')
            {
                uctx.cmd_delim = LEX_PIPE;
                break;
            }
            fname = u_token(&p);
            if (fname == 0 || fname[0] == '<' || fname[0] == '>' ||
                    fname[0] == '|')
            {
                u_error(-EINVAL);
                uctx.cmd_delim = LEX_ERR;
                break;
            }
            fd = sys_open(fname, op == '<' ? SYS_O_READ :
                          (SYS_O_WRITE | SYS_O_CREATE |
                           (append != 0 ? SYS_O_APPEND : SYS_O_TRUNC)));
            if (fd < 0)
            {
                u_error(fd);
                uctx.cmd_delim = LEX_ERR;
                break;
            }
            {
                uint8_t *slot = op == '<' ? &uctx.in_fd : &uctx.out_fd;
                if (*slot >= SYS_FD_FIRST)
                    sys_close((int)*slot);
                *slot = (uint8_t)fd;
            }
        }
        else if (uctx.cmd_argc < SHELL_MAX_ARGS)
        {
            uctx.arg_off[uctx.cmd_argc] = (uint8_t)(tok - uctx.input_buffer);
            uctx.cmd_argc++;
        }
    }
    uctx.input_len = (uint8_t)(p - uctx.input_buffer);
}
static void close_redirs(void)
{
    if ((unsigned int)(uctx.in_fd - SYS_FD_FIRST) < (unsigned int)CFG_MAX_FDS)
        sys_close((int)uctx.in_fd);
    if ((unsigned int)(uctx.out_fd - SYS_FD_FIRST) < (unsigned int)CFG_MAX_FDS)
        sys_close((int)uctx.out_fd);
}

static void stage_prepare(void)
{
    if (uctx.in_fd == UFD_NONE)
        uctx.in_fd = (uint8_t)(uctx.cmd_stage == 0 ? SYS_FD_STDIN :
                               UFD_RING);
    if (uctx.out_fd == UFD_NONE)
        uctx.out_fd = (uint8_t)(uctx.cmd_delim == LEX_PIPE ? UFD_RING :
                                SYS_FD_STDOUT);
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
    uctx.in_fd = SYS_FD_STDIN;
    uctx.out_fd = SYS_FD_STDOUT;
}

static void run_line(void)
{
    uctx.cmd_stage = 0;
    for (;;)
    {
        uint8_t bank = (uint8_t)(uctx.cmd_stage & 1u);
        uctx.ring_pos[bank] = 0;
        uctx.ring_len[bank] = 0;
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
            uctx.cmd_stage++;
        else
            break;
    }
    shell_reset();
}

void userland_run(void)
{
    shell_reset();
    print_prompt();
    for (;;)
    {
        int c;
        if (sys_read(SYS_FD_STDIN, (char *)uctx.tool.buf, 1) <= 0)
            continue;
        c = (unsigned char)uctx.tool.buf[0];
        if (c == '\r' || c == '\n')
        {
            unewline();
            uctx.input_buffer[uctx.input_len] = '\0';
            if (uctx.input_len > 0)
            {
                uctx.input_len = 0;
                run_line();
            }
            else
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
        else if ((unsigned)(c - 32) < 95 && uctx.input_len < INPUT_LEN - 1)
        {
            uctx.input_buffer[uctx.input_len++] = (char)c;
            uraw_write((char *)uctx.tool.buf, 1);
        }
    }
}
