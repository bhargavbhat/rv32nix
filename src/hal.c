#include "hal.h"
#include "kctx.h"

void hal_init(void)
{
    hal_ops.console_init();
    if (hal_ops.timer_enable)
        hal_ops.timer_enable();
}
