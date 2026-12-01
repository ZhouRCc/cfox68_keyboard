#include "module/keymap.h"
#include "module/key_scan.hpp"
#include "main.h"
#include "module/lighting.h"
#include <string.h>

extern const uint8_t keymaps[KEYMAP_LAYERS][MATRIX_ROWS][MATRIX_COLS];
static keymap_t active, staged;
static uint32_t owner;
static uint16_t received;
static uint8_t request[KEYMAP_REPORT_SIZE], response[KEYMAP_REPORT_SIZE];
static volatile bool pending;
enum { INFO = 1, READ_ROW, BEGIN_EDIT, WRITE_ROW, APPLY, SAVE, DEFAULT_ROW };
enum { OK, BUSY, INVALID, INCOMPLETE, FLASH_FAILED };

static void default_row(unsigned layer, unsigned row, key_binding_t *dest)
{
    for (unsigned col = 0; col < MATRIX_COLS; col++)
        dest[col] = {keymaps[layer][row][col], 0};
}

void Keymap_Init(void)
{
    if (!Settings_Read(SETTINGS_KEYS, active))
        for (unsigned layer = 0; layer < KEYMAP_LAYERS; layer++)
            for (unsigned row = 0; row < MATRIX_ROWS; row++)
                default_row(layer, row, active[layer][row]);
}

void Keymap_Snapshot(keymap_t dest)
{
    // 单核 MCU 上与下面的整表提交互斥，一轮按键扫描只读这份副本。
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    memcpy(dest, active, sizeof(active));
    __set_PRIMASK(mask);
}

// EP0 收发只复制一个报告，CRC 和 Flash 擦写都放在 Flash 任务中。
void Keymap_Request(const uint8_t *packet)
{
    if (pending) return;
    memcpy(request, packet, sizeof(request));
    memcpy(response, packet, 8);
    response[2] = BUSY;
    pending = true;
}

void Keymap_Reply(uint8_t *packet)
{
    memcpy(packet, response, sizeof(response));
}

static bool valid_binding(key_binding_t binding)
{
    uint8_t key = binding.code;
    if (key >= KC_A && key <= 0x65) return true;
    return binding.modifiers == 0 && (key == KC_NO || (key >= KC_LCTL && key <= KC_RGUI) ||
           (key >= RGB_START && key < RGB_NUM) || key >= KC_DFU);
}

static uint8_t command(uint8_t *packet)
{
    const unsigned line = packet[3];
    const unsigned layer = line / MATRIX_ROWS, row = line % MATRIX_ROWS;
    uint32_t token;
    memcpy(&token, packet + 4, sizeof(token));
    uint8_t *data = packet + 8;
    if (packet[0] >= LIGHT_OPEN && packet[0] <= LIGHT_UNDO)
        return Lighting_Command(packet[0], line, token, data);
    switch (packet[0]) {
    case INFO:
        memcpy(data, "CF68", 4);
        data[4] = 1;  // 协议及布局版本
        data[5] = KEYMAP_LAYERS;
        data[6] = MATRIX_ROWS;
        data[7] = MATRIX_COLS;
        data[8] = 2; // RGB 表示上限以内的相对颜色，灯带输出由固件限幅
        return OK;
    case READ_ROW:
    case DEFAULT_ROW:
        if (layer >= KEYMAP_LAYERS) return INVALID;
        if (packet[0] == READ_ROW) memcpy(data, active[layer][row], sizeof(active[0][0]));
        else {
            key_binding_t defaults[MATRIX_COLS];
            default_row(layer, row, defaults);
            memcpy(data, defaults, sizeof(defaults));
        }
        return OK;
    case BEGIN_EDIT:
        if (!token) return INVALID;
        owner = token;
        received = 0;
        return OK;
    case WRITE_ROW:
        if (!owner || token != owner || layer >= KEYMAP_LAYERS) return INVALID;
        for (unsigned col = 0; col < MATRIX_COLS; col++)
            if (!valid_binding({data[col*2], data[col*2+1]})) return INVALID;
        memcpy(staged[layer][row], data, sizeof(staged[0][0]));
        received |= 1U << line;
        return OK;
    case APPLY:
    case SAVE: {
        if (!owner || token != owner || received != (1U << (KEYMAP_LAYERS*MATRIX_ROWS)) - 1U)
            return INCOMPLETE;
        if (packet[0] == SAVE && !Settings_Save(SETTINGS_KEYS, staged)) return FLASH_FAILED;
        uint32_t mask = __get_PRIMASK();
        __disable_irq();
        memcpy(active, staged, sizeof(active));
        __set_PRIMASK(mask);
        owner = 0;
        return OK;
    }
    default:
        return INVALID;
    }
}

void Keymap_Poll(void)
{
    if (!pending) return;
    uint8_t result[KEYMAP_REPORT_SIZE];
    memcpy(result, request, sizeof(result));
    result[2] = command(result);
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    memcpy(response, result, sizeof(result));
    pending = false;
    __set_PRIMASK(mask);
}
