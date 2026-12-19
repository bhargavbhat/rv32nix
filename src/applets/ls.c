#include "applets.h"
#include "uapi.h"

static char *ls_path(char *dst, const char *base, const char *name)
{
    char *p = dst;
    if (*base != 0)
    {
        while (*base != 0)
            *p++ = *base++;
        if (p[-1] != '/')
            *p++ = '/';
    }
    while (*name != 0)
        *p++ = *name++;
    *p = 0;
    return dst;
}

int applet_ls(int argc)
{
    uctx.tool.ls.long_mode = 0;
    uctx.tool.ls.index = 0;
    uctx.tool.ls.base = "";
    if (argc > 1)
    {
        const char *arg = u_arg(1);
        if (arg[0] == '-' && arg[1] == 'l' && arg[2] == 0)
        {
            uctx.tool.ls.long_mode = 1;
            if (argc > 2)
                uctx.tool.ls.base = u_arg(2);
        }
        else
            uctx.tool.ls.base = u_arg(1);
    }
    for (;;)
    {
        int is_dir = 0;
        int rc = sys_readdir(uctx.tool.ls.base, (int)uctx.tool.ls.index,
                             uctx.tool.ls.name, NAME_LEN, &is_dir);
        if (rc < 0)
        {
            u_error(U_DIAG_NOT_FOUND);
            return rc;
        }
        if (rc == 0)
            break;
        if (uctx.tool.ls.long_mode != 0)
        {
            ls_path(uctx.tool.ls.full, uctx.tool.ls.base, uctx.tool.ls.name);
            if (sys_stat(uctx.tool.ls.full, &uctx.tool.ls.st) == 0)
            {
                if (uctx.tool.ls.st.is_dir != 0)
                    uputs("dir ");
                else
                {
                    put_u16(uctx.tool.ls.st.size);
                    uspace();
                }
            }
            uputs(uctx.tool.ls.name);
            if (is_dir != 0)
                uputs("/");
            unewline();
        }
        else
        {
            uputs(uctx.tool.ls.name);
            uputs(is_dir != 0 ? "/  " : "  ");
        }
        uctx.tool.ls.index++;
    }
    if (uctx.tool.ls.long_mode == 0)
        unewline();
    return 0;
}
