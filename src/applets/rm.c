#include "applets.h"
#include "uapi.h"

int applet_rm(int argc)
{
    int i;
    int rc = 0;
    if (argc < 2)
    {
        uusage(u_arg(0));
        return -1;
    }
    for (i = 1; i < argc; i++)
    {
        int r = sys_remove(u_arg(i));
        if (r < 0)
        {
            u_error(r == -EBUSY ? U_DIAG_BUSY : U_DIAG_NOT_FOUND);
            rc = r;
        }
    }
    return rc;
}
