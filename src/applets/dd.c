#include "applets.h"
#include "uapi.h"

int applet_dd(int argc)
{
    uctx.tool.dd.inpath = 0;
    uctx.tool.dd.outpath = 0;
    uctx.tool.dd.has_count = 0;
    uctx.tool.dd.count = 0;
    uctx.tool.dd.argc = argc;
    for (uctx.tool.dd.i = 1; (int)uctx.tool.dd.i < uctx.tool.dd.argc;
            uctx.tool.dd.i++)
    {
        uctx.tool.dd.arg = u_arg((int)uctx.tool.dd.i);
        if ((uctx.tool.dd.v = u_after(uctx.tool.dd.arg, "if=")) != 0)
            uctx.tool.dd.inpath = uctx.tool.dd.v;
        else if ((uctx.tool.dd.v = u_after(uctx.tool.dd.arg, "of=")) != 0)
            uctx.tool.dd.outpath = uctx.tool.dd.v;
        else if ((uctx.tool.dd.v = u_after(uctx.tool.dd.arg, "count=")) != 0)
        {
            uctx.tool.dd.count = (uint16_t)atoi_small(uctx.tool.dd.v);
            uctx.tool.dd.has_count = 1;
        }
        else
        {
            uusage(u_arg(0));
            return -1;
        }
    }
    if (uctx.tool.dd.inpath == 0 || uctx.tool.dd.outpath == 0)
    {
        uusage(u_arg(0));
        return -1;
    }
    return u_copy_paths(uctx.tool.dd.inpath, uctx.tool.dd.outpath,
                        uctx.tool.dd.has_count != 0 ? (int)uctx.tool.dd.count : -1);
}
