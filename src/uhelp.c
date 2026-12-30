#include "syscall.h"
#include "userland.h"
#include "uapi.h"

int udec(int v, char *buf)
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
            buf[n++] = (char)('0' + digit);
            started = 1;
        }
    }
    return n;
}

void put_u16(int v)
{
    char buf[4];
    int n = udec(v, buf);
    uout_write(buf, n);
}

int u_copy_paths(const char *inpath, const char *outpath)
{
    int in_fd = sys_open(inpath, SYS_O_READ);
    int out_fd;
    int err = 0;
    if (in_fd < 0)
    {
        u_error(in_fd);
        return -1;
    }
    out_fd = sys_open(outpath, SYS_O_WRITE | SYS_O_CREATE | SYS_O_TRUNC);
    if (out_fd < 0)
        err = out_fd;
    else
    {
        for (;;)
        {
            char ch;
            int n = sys_read(in_fd, &ch, 1);
            int wrote;
            if (n == 0)
                break;
            if (n < 0)
            {
                err = n;
                break;
            }
            wrote = sys_write(out_fd, &ch, 1);
            if (wrote < 0)
            {
                err = wrote;
                break;
            }
        }
        sys_close(out_fd);
    }
    sys_close(in_fd);
    if (err < 0)
    {
        u_error(err);
        return -1;
    }
    return 0;
}
