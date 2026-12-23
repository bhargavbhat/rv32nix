#include "applets.h"
#include "uapi.h"

int applet_mkdir(int argc)
{
    int rc;
    if (argc < 2)
    {
        uusage(u_arg(0));
        return -1;
    }
    rc = sys_mkdir(u_arg(1));
    if (rc < 0)
        u_error_path(rc);
    return rc;
}
