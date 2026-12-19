#include "applets.h"
#include "uapi.h"

int applet_tail(int argc)
{
    uint16_t limit;
    char mode;
    int start;
    int fd = -1;
    char ch;
    if (u_parse_range(argc, &mode, &limit, &start) < 0)
    {
        uusage(u_arg(0));
        return -1;
    }
    if (start < argc)
    {
        int total = 0;
        int shown;
        fd = sys_open(u_arg(start), SYS_O_READ);
        if (fd < 0)
        {
            u_error(U_DIAG_NOT_FOUND);
            return -1;
        }
        if (limit == 0)
        {
            sys_close(fd);
            return 0;
        }
        if (mode != 0)
        {
            int size = sys_lseek(fd, 0, SYS_SEEK_END);
            int skip = size - (int)limit;
            if (skip < 0)
                skip = 0;
            sys_lseek(fd, skip, SYS_SEEK_SET);
        }
        else
        {
            while (sys_read(fd, &ch, 1) > 0)
            {
                if (ch == '\n')
                    total++;
            }
            sys_lseek(fd, 0, SYS_SEEK_SET);
            shown = total - (int)limit;
            if (shown < 0)
                shown = 0;
            while (shown > 0 && sys_read(fd, &ch, 1) > 0)
            {
                if (ch == '\n')
                    shown--;
            }
        }
        while (sys_read(fd, &ch, 1) > 0)
            uout_write(&ch, 1);
        sys_close(fd);
        return 0;
    }
    {
        uint8_t *ring = uctx.tool.buf;
        int total = 0;
        int avail;
        int pos;
        int k;
        while (uin_read(&ch, 1) > 0)
        {
            ring[total & (TOOL_BYTES - 1)] = (uint8_t)ch;
            total++;
        }
        if (limit == 0)
            return 0;
        avail = total > TOOL_BYTES ? TOOL_BYTES : total;
        if (mode != 0)
            pos = total - ((int)limit < avail ? (int)limit : avail);
        else
        {
            int lines = 0;
            pos = total - avail;
            k = total - 1;
            if (k >= 0 && ring[k & (TOOL_BYTES - 1)] == '\n')
                k--;
            while (k >= total - avail)
            {
                if (ring[k & (TOOL_BYTES - 1)] == '\n')
                {
                    lines++;
                    if (lines >= (int)limit)
                    {
                        pos = k + 1;
                        break;
                    }
                }
                k--;
            }
        }
        for (k = pos; k < total; k++)
        {
            ch = (char)ring[k & (TOOL_BYTES - 1)];
            uout_write(&ch, 1);
        }
    }
    return 0;
}
