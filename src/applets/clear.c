#include "applets.h"
#include "uapi.h"

int applet_clear(int argc)
{
    (void)argc;
    uout_write("\033[2J\033[H", 7);
    return 0;
}
