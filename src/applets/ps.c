#include "applets.h"
#include "uapi.h"

int applet_ps(int argc)
{
    static const char states[] = "URRSZZZZ";
    int index;
    (void)argc;
    for (index = 0; index < CFG_MAX_PROCS; index++)
    {
        int info = sys_ps_info(index);
        unsigned int state;
        if (info < 0)
            continue;
        state = (unsigned int)info & 7u;
        put_u16(index);
        uspace();
        uout_write(&states[state], 1);
        unewline();
    }
    return 0;
}
