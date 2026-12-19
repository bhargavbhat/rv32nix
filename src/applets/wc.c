#include "applets.h"
#include "uapi.h"

int applet_wc(int argc)
{
    uctx.tool.wc.i = 1;
    uctx.tool.wc.argc = argc;
    uctx.tool.wc.flags = 7;
    uctx.tool.wc.fd = -1;
    uctx.tool.wc.bytes = 0;
    uctx.tool.wc.lines = 0;
    uctx.tool.wc.words = 0;
    uctx.tool.wc.inword = 0;
    while (uctx.tool.wc.i < uctx.tool.wc.argc)
    {
        const char *opt = u_arg(uctx.tool.wc.i);
        if (opt[0] != '-' || opt[1] == 0)
            break;
        if (uctx.tool.wc.flags == 7)
            uctx.tool.wc.flags = 0;
        while (*++opt != 0)
        {
            uint8_t bit = (uint8_t)(*opt == 'l' ? 1u : (*opt == 'w' ? 2u : (*opt == 'c' ? 4u : 0u)));
            uctx.tool.wc.flags = (uint8_t)(uctx.tool.wc.flags | bit);
        }
        uctx.tool.wc.i++;
    }
    if (uctx.tool.wc.i < uctx.tool.wc.argc)
    {
        uctx.tool.wc.fd = sys_open(u_arg(uctx.tool.wc.i), SYS_O_READ);
        if (uctx.tool.wc.fd < 0)
        {
            u_error(U_DIAG_NOT_FOUND);
            return -1;
        }
    }
    while (u_read_byte(uctx.tool.wc.fd, &uctx.tool.wc.ch) > 0)
    {
        uctx.tool.wc.bytes++;
        if (uctx.tool.wc.ch == '\n')
            uctx.tool.wc.lines++;
        if (uctx.tool.wc.ch == ' ' ||
                (unsigned int)(uctx.tool.wc.ch - '\t') < 5u)
            uctx.tool.wc.inword = 0;
        else
        {
            if (uctx.tool.wc.inword == 0)
                uctx.tool.wc.words++;
            uctx.tool.wc.inword = 1;
        }
    }
    if (uctx.tool.wc.fd >= 0)
        sys_close(uctx.tool.wc.fd);
    {
        int k;
        for (k = 0; k < 3; k++)
        {
            int value = k == 0 ? (int)uctx.tool.wc.lines :
                        (k == 1 ? (int)uctx.tool.wc.words : (int)uctx.tool.wc.bytes);
            if ((uctx.tool.wc.flags & (1u << k)) == 0)
                continue;
            put_u16(value);
            uspace();
        }
    }
    if (uctx.tool.wc.i < uctx.tool.wc.argc)
        uputs(u_arg(uctx.tool.wc.i));
    unewline();
    return 0;
}
