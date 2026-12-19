#include "applets.h"
#include "uapi.h"

int applet_cp(int argc)
{
    if (argc < 3)
    {
        uusage(u_arg(0));
        return -1;
    }
    return u_copy_paths(u_arg(1), u_arg(2), -1);
}
