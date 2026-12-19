#include "applets.h"
#include "uapi.h"

int applet_cd(int argc)
{
    int rc = sys_chdir(argc > 1 ? u_arg(1) : "/");
    if (rc < 0)
    {
        u_error(U_DIAG_NOT_FOUND);
        return rc;
    }
    return 0;
}
