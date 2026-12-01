#include "task/userTask.h"
#include "module/keymap.h"
#include "module/lighting.h"
#include "main.h"

void FunctionFlash(void *argument)
{
    (void)argument;
    const uint32_t ticks = osKernelGetTickFreq();
    while (1) {
        uint32_t flags = osThreadFlagsGet() & 15U;
        if (flags) osThreadFlagsClear(flags);
        Lighting_Hotkeys(flags, HAL_GetTick());
        Keymap_Poll();
        osDelay((ticks + 99U) / 100U);
    }
}

