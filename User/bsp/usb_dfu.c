#include "usb_dfu.h"
#include "stm32f4xx_hal.h"

#define DFU_REQUEST_MAGIC 0x43444655U

/* 地址由链接脚本固定，启动代码不会清零这两个字。 */
extern volatile uint32_t __boot_request[2];

void USB_DFU_Request(void)
{
    __disable_irq();
    __boot_request[0] = DFU_REQUEST_MAGIC;
    __boot_request[1] = ~DFU_REQUEST_MAGIC;
    __DSB();
    NVIC_SystemReset();
}

bool USB_DFU_TakeRequest(void)
{
    bool requested = __HAL_RCC_GET_FLAG(RCC_FLAG_SFTRST) &&
                     __boot_request[0] == DFU_REQUEST_MAGIC &&
                     __boot_request[1] == ~DFU_REQUEST_MAGIC;
    __boot_request[0] = 0;
    __boot_request[1] = 0;
    __HAL_RCC_CLEAR_RESET_FLAGS();
    return requested;
}
