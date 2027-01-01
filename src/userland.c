#include "syscall.h"
#include "userland.h"
#include "applets.h"
#include "uapi.h"
#include "process.h"

struct uctx uctx __attribute__((section(".ubss")));
union tool_mem tool;
uint8_t pipe_ring[PIPE_BYTES];
static uint8_t pipe_rpos;
static uint8_t pipe_wpos;

static const char applet_names[] =
    "echo\0cd\0pwd\0ls\0cat\0cp\0rm\0mv\0mkdir\0rmdir\0mount\0umount\0ps\0kill\0sleep\0";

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
    if ((unsigned int)index >= (unsigned int)utask->cmd_argc)
        return 0;
    return &utask->input_buffer[utask->arg_off[index]];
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
    if (utask->out_fd == UFD_RING)
    {
        int n = 0;
        while (n < len &&
                (uint8_t)(pipe_wpos - pipe_rpos) < (uint8_t)PIPE_BYTES)
        {
            pipe_ring[pipe_wpos & (PIPE_BYTES - 1)] = (uint8_t)buf[n++];
            pipe_wpos++;
        }
        return n;
    }
    return sys_write((int)utask->out_fd, buf, len);
}

int u_read_byte(int fd, char *ch)
{
    if (fd >= 0)
        return sys_read(fd, ch, 1);
    if (utask->in_fd == UFD_RING)
    {
        if (utask->ring_pos < utask->ring_len)
        {
            *ch = (char)pipe_ring[utask->ring_pos & (PIPE_BYTES - 1)];
            utask->ring_pos++;
            pipe_rpos = utask->ring_pos;
            return 1;
        }
        return 0;
    }
    return sys_read((int)utask->in_fd, ch, 1);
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
    char *p = &utask->input_buffer[utask->input_len];
    char *tok;
    utask->cmd_argc = 0;
    utask->cmd_delim = LEX_END;
    utask->in_fd = UFD_NONE;
    utask->out_fd = UFD_NONE;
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
                utask->cmd_delim = LEX_PIPE;
                break;
            }
            fname = u_token(&p);
            if (fname == 0 || fname[0] == '<' || fname[0] == '>' ||
                    fname[0] == '|')
            {
                u_error(-EINVAL);
                utask->cmd_delim = LEX_ERR;
                break;
            }
            fd = sys_open(fname, op == '<' ? SYS_O_READ :
                          (SYS_O_WRITE | SYS_O_CREATE |
                           (append != 0 ? SYS_O_APPEND : SYS_O_TRUNC)));
            if (fd < 0)
            {
                u_error(fd);
                utask->cmd_delim = LEX_ERR;
                break;
            }
            {
                uint8_t *slot = op == '<' ? &utask->in_fd : &utask->out_fd;
                if (*slot >= SYS_FD_FIRST)
                    sys_close((int)*slot);
                *slot = (uint8_t)fd;
            }
        }
        else if (utask->cmd_argc < SHELL_MAX_ARGS)
        {
            utask->arg_off[utask->cmd_argc] = (uint8_t)(tok - utask->input_buffer);
            utask->cmd_argc++;
        }
    }
    utask->input_len = (uint8_t)(p - utask->input_buffer);
}
static void close_redirs(void)
{
    if ((unsigned int)(utask->in_fd - SYS_FD_FIRST) < (unsigned int)CFG_MAX_FDS)
        sys_close((int)utask->in_fd);
    if ((unsigned int)(utask->out_fd - SYS_FD_FIRST) < (unsigned int)CFG_MAX_FDS)
        sys_close((int)utask->out_fd);
}

static void stage_prepare(void)
{
    if (utask->in_fd == UFD_NONE)
    {
        if (utask->cmd_stage == 0)
            utask->in_fd = SYS_FD_STDIN;
        else
        {
            utask->in_fd = UFD_RING;
            utask->ring_pos = pipe_rpos;
            utask->ring_len = pipe_wpos;
        }
    }
    if (utask->out_fd == UFD_NONE)
        utask->out_fd = (uint8_t)(utask->cmd_delim == LEX_PIPE ? UFD_RING :
                                  SYS_FD_STDOUT);
}

static void stage_cleanup(void)
{
    close_redirs();
    utask->in_fd = SYS_FD_STDIN;
    utask->out_fd = SYS_FD_STDOUT;
}

__attribute__((noinline)) static void shell_reset(void)
{
    utask->input_len = 0;
    utask->in_fd = SYS_FD_STDIN;
    utask->out_fd = SYS_FD_STDOUT;
}

static void run_line(void)
{
    utask->cmd_stage = 0;
    pipe_rpos = 0;
    pipe_wpos = 0;
    for (;;)
    {
        parse_stage();
        if (utask->cmd_delim == LEX_ERR)
        {
            close_redirs();
            break;
        }
        if (utask->cmd_argc > 0)
        {
            stage_prepare();
            run_one((int)utask->cmd_argc);
            stage_cleanup();
        }
        else
            close_redirs();
        if (utask->cmd_delim == LEX_PIPE)
            utask->cmd_stage++;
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
        if (sys_read(SYS_FD_STDIN, (char *)tool.buf, 1) <= 0)
            continue;
        c = (unsigned char)tool.buf[0];
        if (c == '\r' || c == '\n')
        {
            unewline();
            utask->input_buffer[utask->input_len] = '\0';
            if (utask->input_len > 0)
            {
                utask->input_len = 0;
                run_line();
            }
            else
                shell_reset();
            print_prompt();
        }
        else if (c == 8 || c == 127)
        {
            if (utask->input_len > 0)
            {
                utask->input_len--;
                utask->input_buffer[utask->input_len] = '\0';
                uraw_write("\b \b", 3);
            }
        }
        else if ((unsigned)(c - 32) < 95 && utask->input_len < INPUT_LEN - 1)
        {
            utask->input_buffer[utask->input_len++] = (char)c;
            uraw_write((char *)tool.buf, 1);
        }
    }
}
