#include "applets.h"
#include "uapi.h"

int applet_pwd(int argc)
{
    (void)argc;
    sys_getcwd((char *)uctx.tool.buf, NAME_LEN);
    uputs((char *)uctx.tool.buf);
    unewline();
    return 0;
}
