#include "applets.h"
#include "uapi.h"

static int u_contains(const uint8_t *line, int len, const char *pat)
{
    int i = 0;
    for (;;)
    {
        int j = 0;
        while (pat[j] != '\0' && i + j < len && line[i + j] == (uint8_t)pat[j])
            j++;
        if (pat[j] == '\0')
            return 1;
        if (i + j >= len)
            return 0;
        i++;
    }
}

int applet_grep(int argc)
{
    int fd = -1;
    int len = 0;
    int rc = 0;
    char ch;
    uint8_t *buf = uctx.tool.buf;
    if (argc < 2)
    {
        uusage(u_arg(0));
        return -1;
    }
    if (argc > 2)
    {
        fd = sys_open(u_arg(2), SYS_O_READ);
        if (fd < 0)
        {
            u_error(U_DIAG_NOT_FOUND);
            return -1;
        }
    }
    while ((rc = u_read_byte(fd, &ch)) > 0)
    {
        if (ch == '\r')
            continue;
        if (ch == '\n')
        {
            if (u_contains(buf, len, u_arg(1)) != 0)
            {
                uout_write((const char *)buf, len);
                unewline();
            }
            len = 0;
        }
        else if (len < TOOL_BYTES)
            buf[len++] = (uint8_t)ch;
    }
    if (len > 0 && u_contains(buf, len, u_arg(1)) != 0)
    {
        uout_write((const char *)buf, len);
        unewline();
    }
    if (fd >= 0)
        sys_close(fd);
    return rc < 0 ? rc : 0;
}
