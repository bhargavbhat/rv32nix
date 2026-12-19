#include "applets.h"
#include "uapi.h"

int applet_touch(int argc)
{
    int i;
    if (argc < 2)
    {
        uusage(u_arg(0));
        return -1;
    }
    for (i = 1; i < argc; i++)
    {
        int fd = sys_open(u_arg(i), SYS_O_WRITE | SYS_O_CREATE);
        if (fd < 0)
        {
            u_error(U_DIAG_NOT_FOUND);
            return fd;
        }
        sys_close(fd);
    }
    return 0;
}
