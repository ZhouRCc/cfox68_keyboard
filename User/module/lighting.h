#pragma once
#include "task/TopDefine.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { MODE_BREATH, MODE_LIGHT, MODE_PRESS };
// 固件固定的灯带输出上限。默认紫色 #300030 单通道最高 48，RGB 合计 96。
enum { LIGHT_CHANNEL_MAX = 48, LIGHT_SUM_MAX = 96 };
typedef struct {
    uint8_t on, mode, rgb[3];
} light_group_t;

// 固定的存储及 USB 格式：两组灯、68 个覆盖位、68 个 RGB、一个对齐字节。
typedef struct {
    light_group_t group[LED_TYPE_NUM];
    uint8_t mask[(KEY_NUM+7)/8];
    uint8_t colors[KEY_NUM][3];
    uint8_t reserved;
} light_config_t;

enum { LIGHT_OPEN = 16, LIGHT_READ, LIGHT_WRITE, LIGHT_PREVIEW, LIGHT_SAVE, LIGHT_UNDO };
void Lighting_Init(void);
void Lighting_Snapshot(light_config_t *dest);
void Lighting_Hotkeys(uint32_t flags, uint32_t now);
uint8_t Lighting_Command(uint8_t op, uint8_t page, uint32_t token, uint8_t *data);
int Lighting_Indicator(uint32_t now);
#ifdef __cplusplus
}
#endif
