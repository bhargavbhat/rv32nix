#include "applets.h"
#include "uapi.h"

int applet_mv(int argc)
{
    int rc;
    if (argc < 3)
    {
        uusage(u_arg(0));
        return -1;
    }
    rc = sys_rename(u_arg(1), u_arg(2));
    if (rc < 0)
        u_error_path(rc);
    return rc;
}
