#include "task/userTask.h"
#include "module/keymap.h"
#include "device/settings.h"

void FunctionFlash(void *argument)
{
    (void)argument;
    msg_flash_t light;
    bool dirty = false;
    uint32_t changed = 0;
    const uint32_t ticks = osKernelGetTickFreq();
    while (1) {
        Keymap_Poll();
        if (osMessageQueueGet(robotStruct.msgq.q_flash_send, &light, nullptr, 0) == osOK) {
            dirty = true;
            changed = osKernelGetTickCount();
        }
        // 调灯立即生效，停止调整两秒后只保存最后的颜色和模式。
        if (dirty && osKernelGetTickCount() - changed >= 2U * ticks) {
            dirty = !Settings_Save(SETTINGS_LIGHT, light.data);
            changed = osKernelGetTickCount();
        }
        osDelay((ticks + 99U) / 100U);
    }
}

