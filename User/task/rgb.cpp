#include "device/ws2812b.h"
#include "task/userTask.h"

WS2812 rgb;
void FunctionRgb(void *argument)
{
    (void)argument;
    const uint32_t delay_tick = osKernelGetTickFreq() / TASK_FREQ_RGB;
    uint32_t tick = osKernelGetTickCount();
    while (1) {
        rgb.wsLoop();
        tick += delay_tick;
        osDelayUntil(tick);
    }
}
