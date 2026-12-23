#include "applets.h"
#include "uapi.h"

int applet_ls(int argc)
{
    int long_mode = 0;
    int path_arg = 0;
    int index;
    const char *path = "";
    if (argc > 1)
    {
        const char *arg = u_arg(1);
        if (arg[0] == '-' && arg[1] == 'l' && arg[2] == 0)
        {
            long_mode = 1;
            if (argc > 2)
                path_arg = 2;
        }
        else
            path_arg = 1;
    }
    if (path_arg != 0)
        path = u_arg(path_arg);
    if (long_mode != 0 && path_arg != 0)
    {
        if (sys_stat(path, &uctx.tool.ls.st) == 0 &&
                uctx.tool.ls.st.is_dir == 0)
        {
            put_u16(uctx.tool.ls.st.size);
            uspace();
            uputs(path);
            unewline();
            return 0;
        }
    }
    for (index = 0;; index++)
    {
        int rc = sys_readdir(path, index, uctx.tool.ls.name, NAME_LEN,
                             &uctx.tool.ls.st);
        int is_dir;
        if (rc < 0)
        {
            u_error(U_DIAG_NOT_FOUND);
            return rc;
        }
        if (rc == 0)
            break;
        is_dir = uctx.tool.ls.st.is_dir != 0;
        if (long_mode != 0)
        {
            if (is_dir)
                uputs("dir ");
            else
            {
                put_u16(uctx.tool.ls.st.size);
                uspace();
            }
        }
        uputs(uctx.tool.ls.name);
        if (is_dir)
            uputs("/");
        if (long_mode != 0)
            unewline();
        else
            uputs("  ");
    }
    if (long_mode == 0)
        unewline();
    return 0;
}
