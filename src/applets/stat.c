#include "applets.h"
#include "uapi.h"

int applet_stat(int argc)
{
    int rc;
    if (argc < 2)
    {
        uusage(u_arg(0));
        return -1;
    }
    rc = sys_stat(u_arg(1), &uctx.tool.stat.st);
    if (rc < 0)
    {
        u_error(U_DIAG_NOT_FOUND);
        return rc;
    }
    if (uctx.tool.stat.st.is_dir != 0)
        uputs("dir ");
    else
    {
        uputs("size=");
        put_u16(uctx.tool.stat.st.size);
        uspace();
    }
    uputs(u_arg(1));
    unewline();
    return 0;
}
