#include "hal.h"

const struct hal_ops *hal = 0;

void hal_init(void)
{
    hal = (HAL_PLATFORM == HAL_PLATFORM_CH32V003) ? &hal_ops_ch32v003
          : &hal_ops_qemu_virt;
    hal->console_init();
}
