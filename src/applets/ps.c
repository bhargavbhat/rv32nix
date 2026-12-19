#include "applets.h"
#include "uapi.h"

int applet_ps(int argc)
{
    static const char states[] = "URRSZ";
    (void)argc;
    for (uctx.tool.ps.index = 0; uctx.tool.ps.index < CFG_MAX_PROCS;
            uctx.tool.ps.index++)
    {
        uctx.tool.ps.info = sys_ps_info(uctx.tool.ps.index);
        if (uctx.tool.ps.info < 0)
            continue;
        {
            char ch = (char)('0' + uctx.tool.ps.index);
            unsigned int state = (unsigned int)uctx.tool.ps.info & 7u;
            if (state > 4u)
                state = 4u;
            uout_write(&ch, 1);
            uspace();
            uout_write(&states[state], 1);
            uspace();
            if ((((unsigned int)uctx.tool.ps.info >> 8) & 0xFFu) == 31u)
                uout_write("/dev/ ", 6);
            else
                uout_write("/ ", 2);
            put_u16((int)(((unsigned int)uctx.tool.ps.info >> 16) & 0xFFu));
            unewline();
        }
    }
    return 0;
}
