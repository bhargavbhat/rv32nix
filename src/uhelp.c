#include "syscall.h"
#include "userland.h"
#include "uapi.h"

const char *u_after(const char *s, const char *prefix)
{
    while (*prefix != 0)
    {
        if (*s != *prefix)
            return 0;
        s++;
        prefix++;
    }
    return s;
}

int atoi_small(const char *s)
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

void put_u16(int v)
{
    static const uint16_t divs[4] = { 1000, 100, 10, 1 };
    int n = 0;
    int i;
    int started = 0;
    if (v < 0)
        v = 0;
    for (i = 0; i < 4; i++)
    {
        int div = (int)divs[i];
        int digit = 0;
        while (v >= div)
        {
            v -= div;
            digit++;
        }
        if (digit != 0 || started != 0 || div == 1)
        {
            uctx.num_buf[n++] = (char)('0' + digit);
            started = 1;
        }
    }
    uout_write(uctx.num_buf, n);
}

int u_parse_range(int argc, char *mode, uint16_t *count, int *start)
{
    int i = 1;
    *mode = 0;
    *count = 5;
    while (i < argc && u_arg(i)[0] == '-' && u_arg(i)[1] != 0)
    {
        const char *arg = u_arg(i);
        char f = arg[1];
        if (f == 'n' || f == 'c')
        {
            *mode = (char)(f == 'c' ? 1 : 0);
            if (arg[2] != 0)
                *count = (uint16_t)atoi_small(&arg[2]);
            else if (i + 1 < argc)
            {
                *count = (uint16_t)atoi_small(u_arg(i + 1));
                i++;
            }
            else
                return -1;
        }
        i++;
    }
    *start = i;
    return 0;
}

int u_copy_paths(const char *inpath, const char *outpath, int limit)
{
    uctx.tool.copy.limit = limit;
    uctx.tool.copy.copied = 0;
    uctx.tool.copy.rc = 0;
    uctx.tool.copy.in_fd = sys_open(inpath, SYS_O_READ);
    if (uctx.tool.copy.in_fd < 0)
    {
        u_error(U_DIAG_NOT_FOUND);
        return -1;
    }
    uctx.tool.copy.out_fd = sys_open(outpath,
                                     SYS_O_WRITE | SYS_O_CREATE | SYS_O_TRUNC);
    if (uctx.tool.copy.out_fd < 0)
        uctx.tool.copy.rc = -1;
    else
    {
        while (uctx.tool.copy.limit < 0 ||
                uctx.tool.copy.copied < uctx.tool.copy.limit)
        {
            int n = sys_read(uctx.tool.copy.in_fd, &uctx.tool.copy.ch, 1);
            if (n <= 0)
            {
                if (n < 0)
                    uctx.tool.copy.rc = -1;
                break;
            }
            if (sys_write(uctx.tool.copy.out_fd, &uctx.tool.copy.ch, 1) < 0)
            {
                uctx.tool.copy.rc = -1;
                break;
            }
            uctx.tool.copy.copied++;
        }
        sys_close(uctx.tool.copy.out_fd);
    }
    sys_close(uctx.tool.copy.in_fd);
    if (uctx.tool.copy.rc < 0)
    {
        u_error(U_DIAG_NOT_AVAILABLE);
        return -1;
    }
    return 0;
}
