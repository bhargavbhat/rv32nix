#include "applets.h"
#include "uapi.h"

int applet_kill(int argc)
{
    int rc;
    if (argc < 3)
    {
        uusage(u_arg(0));
        return -1;
    }
    rc = sys_kill(atoi_small(u_arg(1)), atoi_small(u_arg(2)));
    if (rc < 0)
        u_error(U_DIAG_NOT_FOUND);
    return rc;
}
