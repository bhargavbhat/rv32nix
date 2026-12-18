#include "hal.h"

void hal_init(void)
{
    kctx.hal = (HAL_PLATFORM == HAL_PLATFORM_CH32V003) ? &hal_ops_ch32v003
               : &hal_ops_qemu_virt;
    kctx.hal->console_init();
    if (kctx.hal->timer_enable)
        kctx.hal->timer_enable();
}
