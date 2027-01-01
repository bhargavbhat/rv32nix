#include "syscall.h"
#include "userland.h"
#include "applets.h"
#include "uapi.h"
#include "process.h"
#include "kctx.h"

struct uctx uctx __attribute__((section(".ubss")));
union tool_mem tool;
uint8_t pipe_ring[PIPE_BYTES];
static uint8_t pipe_rpos;
static uint8_t pipe_wpos;
static uint8_t pipe_eof;
static uint8_t pipe_concurrent;
static uint8_t pipe_child;

static const char applet_names[] =
    "echo\0cd\0pwd\0ls\0cat\0cp\0rm\0mv\0mkdir\0rmdir\0mount\0umount\0ps\0kill\0sleep\0date\0uptime\0true\0false\0test\0jobs\0fg\0";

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
        while (n < len)
        {
            kctx.preempt_count++;
            if ((uint8_t)(pipe_wpos - pipe_rpos) >= (uint8_t)PIPE_BYTES)
            {
                int cst;
                if (pipe_concurrent == 0)
                {
                    kctx.preempt_count--;
                    break;
                }
                cst = sys_ps_info((int)pipe_child);
                if (cst == PROC_ZOMBIE || cst == PROC_UNUSED)
                {
                    kctx.preempt_count--;
                    break;
                }
                proc_sleep_locked(3);
                continue;
            }
            kctx.preempt_count--;
            pipe_ring[pipe_wpos & (PIPE_BYTES - 1)] = (uint8_t)buf[n++];
            pipe_wpos++;
            if (pipe_concurrent != 0)
                proc_wakeup(4);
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
        if (pipe_concurrent != 0)
        {
            for (;;)
            {
                kctx.preempt_count++;
                if (utask->ring_pos != pipe_wpos)
                {
                    kctx.preempt_count--;
                    break;
                }
                if (pipe_eof != 0)
                {
                    kctx.preempt_count--;
                    return 0;
                }
                proc_sleep_locked(4);
            }
        }
        else if (utask->ring_pos >= utask->ring_len)
            return 0;
        *ch = (char)pipe_ring[utask->ring_pos & (PIPE_BYTES - 1)];
        utask->ring_pos++;
        pipe_rpos = utask->ring_pos;
        if (pipe_concurrent != 0)
            proc_wakeup(3);
        return 1;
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
    utask->ring_pos = 0;
    utask->ring_len = 0;
    utask->in_fd = SYS_FD_STDIN;
    utask->out_fd = SYS_FD_STDOUT;
}

static void run_line(int first_stage);

static void bg_runner(void)
{
    run_line(0);
}

static void pipe_runner(void)
{
    run_line(1);
}

static int free_slot(void)
{
    int i;
    for (i = 0; i < MAX_PROCS; i++)
    {
        if (sys_ps_info(i) == PROC_UNUSED)
            return i;
    }
    return -1;
}

int bg_state(void)
{
    if (kctx.bg_pid == 0xFF)
        return PROC_UNUSED;
    return sys_ps_info((int)kctx.bg_pid);
}

void bg_reap(void)
{
    if (kctx.bg_pid != 0xFF && bg_state() == PROC_ZOMBIE)
    {
        (void)sys_wait((int)kctx.bg_pid);
        kctx.bg_pid = 0xFF;
    }
}

__attribute__((noinline)) static int scan_mark(char mark, int *at)
{
    int count = 0;
    int start = -1;
    int len = ulen(utask->input_buffer);
    int i;
    for (i = 0; i <= len; i++)
    {
        char c = i < len ? utask->input_buffer[i] : ' ';
        if (c == ' ')
        {
            if (start >= 0 && i - start == 1 &&
                    utask->input_buffer[start] == mark)
            {
                if (count == 0 && at != 0)
                    *at = start;
                count++;
            }
            start = -1;
        }
        else if (start < 0)
            start = i;
    }
    return count;
}

static int bg_scan(void)
{
    int at = -1;
    int len = ulen(utask->input_buffer);
    int j;
    if (scan_mark('&', &at) == 0)
        return -1;
    for (j = at + 1; j < len; j++)
    {
        if (utask->input_buffer[j] != ' ')
            return -1;
    }
    return at;
}


static void run_line(int first_stage)
{
    int bg = first_stage == 0 ? bg_scan() : -1;
    if (bg >= 0)
    {
        int len = bg;
        int pid;
        while (len > 0 && utask->input_buffer[len - 1] == ' ')
            len--;
        if (bg_state() != PROC_UNUSED && bg_state() != PROC_ZOMBIE)
        {
            u_error(-ENOSPC);
            shell_reset();
            return;
        }
        bg_reap();
        pid = sys_spawn_at(bg_runner, utask->input_buffer, len);
        if (pid < 0)
            u_error(pid);
        else
            kctx.bg_pid = (uint8_t)pid;
        shell_reset();
        return;
    }
    utask->cmd_stage = (uint8_t)first_stage;
    if (first_stage == 0)
    {
        pipe_rpos = 0;
        pipe_wpos = 0;
        pipe_eof = 0;
        pipe_concurrent = 0;
        if (scan_mark('|', 0) == 1 && free_slot() >= 0)
            pipe_concurrent = 1;
    }
    for (;;)
    {
        parse_stage();
        if (utask->cmd_delim == LEX_ERR)
        {
            close_redirs();
            break;
        }
        {
            int child = -1;
            if (pipe_concurrent != 0 && first_stage == 0 &&
                    utask->cmd_stage == 0 &&
                    utask->cmd_delim == LEX_PIPE)
            {
                const char *suffix =
                    &utask->input_buffer[utask->input_len];
                child = sys_spawn_at(pipe_runner, suffix,
                                     ulen(suffix));
                if (child < 0)
                    pipe_concurrent = 0;
                else
                    pipe_child = (uint8_t)child;
            }
            if (utask->cmd_argc > 0)
            {
                stage_prepare();
                run_one((int)utask->cmd_argc);
                stage_cleanup();
            }
            else
                close_redirs();
            if (child >= 0)
            {
                pipe_eof = 1;
                proc_wakeup(4);
                (void)sys_wait(child);
                pipe_concurrent = 0;
                break;
            }
        }
        if (utask->cmd_delim == LEX_PIPE)
            utask->cmd_stage++;
        else
            break;
    }
    shell_reset();
}

__attribute__((noinline)) static void exec_buf(int len)
{
    if (len > 0)
    {
        utask->input_buffer[len] = '\0';
        utask->input_len = 0;
        run_line(0);
    }
}

__attribute__((noinline)) static void run_file_lines(const char *path)
{
    int fd;
    int len = 0;
    int skip = 0;
    char ch;
    if (sys_stat(path, &tool.ls.st) != 0)
    {
        fd = sys_open(path, SYS_O_WRITE | SYS_O_CREATE);
        if (fd < 0)
            return;
        (void)sys_write(fd, "true\n", 5);
        sys_close(fd);
    }
    fd = sys_open(path, SYS_O_READ);
    if (fd < 0)
        return;
    for (;;)
    {
        int rc = sys_read(fd, &ch, 1);
        if (rc <= 0)
        {
            exec_buf(len);
            break;
        }
        if (ch == '\r')
            continue;
        if (ch == '\n')
        {
            exec_buf(len);
            len = 0;
            skip = 0;
        }
        else if (skip == 0)
        {
            if (len < INPUT_LEN - 1)
                utask->input_buffer[len++] = ch;
            else
                skip = 1;
        }
    }
    sys_close(fd);
}

void session_run(void)
{
    if (kctx.boot_done == 0)
    {
        run_file_lines("/etc/rc");
        kctx.boot_done = 1;
    }
    run_file_lines("/etc/profile");
    userland_run();
}

void userland_run(void)
{
    shell_reset();
    utask->ring_len = 0;
    kctx.bg_pid = 0xFF;
    print_prompt();
    for (;;)
    {
        char ch;
        if (sys_read(SYS_FD_STDIN, &ch, 1) <= 0)
            continue;
        if (ch == '\n')
        {
            utask->input_buffer[utask->input_len] = '\0';
            if (utask->input_len > 0)
            {
                utask->input_len = 0;
                run_line(0);
            }
            else
                shell_reset();
            bg_reap();
            print_prompt();
        }
        else if (utask->input_len < INPUT_LEN - 1)
        {
            utask->input_buffer[utask->input_len++] = ch;
        }
    }
}
