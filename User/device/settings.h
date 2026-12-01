#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "task/TopDefine.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KEYMAP_LAYERS 2
#define MATRIX_ROWS 5
#define MATRIX_COLS 15
typedef struct {
    uint8_t code;       // 项目 keycodes_e 中的键值
    uint8_t modifiers;  // 标准 HID 修饰位，可同时选择 Ctrl、Alt 等
} key_binding_t;
typedef key_binding_t keymap_t[KEYMAP_LAYERS][MATRIX_ROWS][MATRIX_COLS];
typedef enum { SETTINGS_LIGHT, SETTINGS_KEYS, SETTINGS_RGB, SETTINGS_RGB_RELATIVE, SETTINGS_COUNT } settings_type_t;

void Settings_Init(void);
bool Settings_Read(settings_type_t type, void *data);
bool Settings_Save(settings_type_t type, const void *data);

#ifdef __cplusplus
}
#endif
