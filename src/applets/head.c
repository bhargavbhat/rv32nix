#include "applets.h"
#include "uapi.h"

int applet_head(int argc)
{
    if (u_parse_range(argc, &uctx.tool.head.mode, &uctx.tool.head.limit,
                      &uctx.tool.head.start) < 0)
    {
        uusage(u_arg(0));
        return -1;
    }
    uctx.tool.head.fd = -1;
    uctx.tool.head.count = 0;
    if (uctx.tool.head.start < argc)
    {
        uctx.tool.head.fd = sys_open(u_arg(uctx.tool.head.start), SYS_O_READ);
        if (uctx.tool.head.fd < 0)
        {
            u_error(U_DIAG_NOT_FOUND);
            return -1;
        }
    }
    while ((uint32_t)uctx.tool.head.count < (uint32_t)uctx.tool.head.limit &&
            u_read_byte(uctx.tool.head.fd, &uctx.tool.head.ch) > 0)
    {
        uout_write(&uctx.tool.head.ch, 1);
        if (uctx.tool.head.mode != 0)
            uctx.tool.head.count++;
        else if (uctx.tool.head.ch == '\n')
            uctx.tool.head.count++;
    }
    if (uctx.tool.head.fd >= 0)
        sys_close(uctx.tool.head.fd);
    return 0;
}
