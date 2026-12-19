#include "applets.h"
#include "uapi.h"

int applet_cat(int argc)
{
    uctx.tool.cat.number = 0;
    uctx.tool.cat.start = 1;
    uctx.tool.cat.line = 0;
    uctx.tool.cat.new_line = 1;
    if (argc > 1 && scmp(u_arg(1), "-n") == 0)
    {
        uctx.tool.cat.number = 1;
        uctx.tool.cat.start = 2;
    }
    uctx.tool.cat.stdin_mode = uctx.tool.cat.start >= argc ? 1 : 0;
    if (uctx.tool.cat.stdin_mode != 0 && (int)uctx.in_fd == SYS_FD_STDIN)
    {
        uusage(u_arg(0));
        return -1;
    }
    for (;;)
    {
        uctx.tool.cat.fd = -1;
        if (uctx.tool.cat.stdin_mode == 0)
        {
            uctx.tool.cat.fd = sys_open(u_arg(uctx.tool.cat.start), SYS_O_READ);
            if (uctx.tool.cat.fd < 0)
                u_error(U_DIAG_NOT_FOUND);
        }
        if (uctx.tool.cat.stdin_mode != 0 || uctx.tool.cat.fd >= 0)
        {
            uctx.tool.cat.ch = 0;
            while (u_read_byte(uctx.tool.cat.fd, &uctx.tool.cat.ch) > 0)
            {
                if (uctx.tool.cat.number != 0 && uctx.tool.cat.new_line != 0)
                {
                    uctx.tool.cat.line++;
                    put_u16(uctx.tool.cat.line);
                    uout_write("\t", 1);
                    uctx.tool.cat.new_line = 0;
                }
                uout_write(&uctx.tool.cat.ch, 1);
                if (uctx.tool.cat.number != 0 && uctx.tool.cat.ch == '\n')
                    uctx.tool.cat.new_line = 1;
            }
            if (uctx.tool.cat.ch != '\n')
            {
                unewline();
                if (uctx.tool.cat.number != 0)
                    uctx.tool.cat.new_line = 1;
            }
            if (uctx.tool.cat.fd >= 0)
                sys_close(uctx.tool.cat.fd);
        }
        if (uctx.tool.cat.stdin_mode != 0)
            break;
        uctx.tool.cat.start++;
        if (uctx.tool.cat.start >= argc)
            break;
    }
    return 0;
}
