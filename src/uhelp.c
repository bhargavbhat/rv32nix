#include "syscall.h"
#include "userland.h"
#include "uapi.h"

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

int u_copy_paths(const char *inpath, const char *outpath)
{
    int in_fd = sys_open(inpath, SYS_O_READ);
    int out_fd;
    int rc = 0;
    if (in_fd < 0)
    {
        u_error(U_DIAG_NOT_FOUND);
        return -1;
    }
    out_fd = sys_open(outpath, SYS_O_WRITE | SYS_O_CREATE | SYS_O_TRUNC);
    if (out_fd < 0)
        rc = -1;
    else
    {
        for (;;)
        {
            char ch;
            int n = sys_read(in_fd, &ch, 1);
            if (n == 0)
                break;
            if (n < 0 || sys_write(out_fd, &ch, 1) < 0)
            {
                rc = -1;
                break;
            }
        }
        sys_close(out_fd);
    }
    sys_close(in_fd);
    if (rc < 0)
    {
        u_error(U_DIAG_NOT_AVAILABLE);
        return -1;
    }
    return 0;
}
