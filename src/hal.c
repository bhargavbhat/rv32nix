#include "hal.h"
#include "kctx.h"

__attribute__((noinline)) void hal_init(void)
{
    kctx.hal = &hal_ops;
    kctx.hal->console_init();
    if (kctx.hal->timer_enable)
        kctx.hal->timer_enable();
}
