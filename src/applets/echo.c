#include "applets.h"
#include "uapi.h"

int applet_echo(int argc)
{
    uctx.tool.echo.i = 1;
    uctx.tool.echo.newline = 1;
    if (argc > 1 && scmp(u_arg(1), "-n") == 0)
    {
        uctx.tool.echo.newline = 0;
        uctx.tool.echo.i = 2;
    }
    uctx.tool.echo.start = uctx.tool.echo.i;
    for (; uctx.tool.echo.i < argc; uctx.tool.echo.i++)
    {
        const char *word = u_arg(uctx.tool.echo.i);
        int rc;
        if (uctx.tool.echo.i > uctx.tool.echo.start)
            uspace();
        rc = uout_write(word, ulen(word));
        if (rc < 0)
        {
            u_error(U_DIAG_NOT_AVAILABLE);
            return -1;
        }
    }
    if (uctx.tool.echo.newline != 0 && unewline() < 0)
    {
        u_error(U_DIAG_NOT_AVAILABLE);
        return -1;
    }
    return 0;
}
