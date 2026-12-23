#include "applets.h"
#include "uapi.h"

int applet_cat(int argc)
{
    struct cat_state *cat = &uctx.tool.cat;
    cat->line = 0;
    cat->number = 0;
    cat->new_line = 1;
    cat->start = 1;
    if (argc > 1 && scmp(u_arg(1), "-n") == 0)
    {
        cat->number = 1;
        cat->start = 2;
    }
    cat->stdin_mode = cat->start >= argc;
    if (cat->stdin_mode != 0 &&
            (int)uctx.in_fd == SYS_FD_STDIN)
    {
        uusage(u_arg(0));
        return -1;
    }
    for (;;)
    {
        cat->fd = -1;
        cat->ch = '\n';
        if (cat->stdin_mode == 0)
        {
            cat->fd = sys_open(u_arg(cat->start),
                               SYS_O_READ);
            if (cat->fd < 0)
                u_error(U_DIAG_NOT_FOUND);
        }
        if (cat->stdin_mode != 0 || cat->fd >= 0)
        {
            while (u_read_byte(cat->fd, &cat->ch) > 0)
            {
                if (cat->number != 0 &&
                        cat->new_line != 0)
                {
                    cat->line++;
                    put_u16((int)cat->line);
                    uout_write("\t", 1);
                    cat->new_line = 0;
                }
                uout_write(&cat->ch, 1);
                if (cat->number != 0 &&
                        cat->ch == '\n')
                    cat->new_line = 1;
            }
            if (cat->ch != '\n')
            {
                unewline();
                if (cat->number != 0)
                    cat->new_line = 1;
            }
            if (cat->fd >= 0)
                sys_close(cat->fd);
        }
        if (cat->stdin_mode != 0)
            break;
        cat->start++;
        if (cat->start >= argc)
            break;
    }
    return 0;
}
