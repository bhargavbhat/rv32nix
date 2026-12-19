#include "applets.h"
#include "uapi.h"

int applet_exit(int argc)
{
    (void)argc;
    sys_exit(0);
    return 0;
}
