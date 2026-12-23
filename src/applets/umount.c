#include "applets.h"
#include "uapi.h"

int applet_umount(int argc)
{
    int rc;
    rc = sys_umount(argc > 1 ? u_arg(1) : 0);
    if (rc < 0)
        u_error(rc == -ENOENT ? U_DIAG_NOT_FOUND :
                (rc == -EBUSY ? U_DIAG_BUSY : U_DIAG_NOT_AVAILABLE));
    return rc;
}
