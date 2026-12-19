#include "applets.h"
#include "uapi.h"

int applet_od(int argc)
{
    static const char hex[] = "0123456789abcdef";
    int fd = -1;
    int col = 0;
    char ch;
    if (argc > 1)
    {
        fd = sys_open(u_arg(1), SYS_O_READ);
        if (fd < 0)
        {
            u_error(U_DIAG_NOT_FOUND);
            return -1;
        }
    }
    while (u_read_byte(fd, &ch) > 0)
    {
        unsigned int v = (unsigned int)(unsigned char)ch;
        uout_write(&hex[v >> 4], 1);
        uout_write(&hex[v & 0x0Fu], 1);
        uspace();
        col++;
        if (col == 16)
        {
            unewline();
            col = 0;
        }
    }
    if (col != 0)
        unewline();
    if (fd >= 0)
        sys_close(fd);
    return 0;
}
