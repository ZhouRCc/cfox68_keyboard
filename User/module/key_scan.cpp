#include "key_scan.hpp"
#include "module/keymap.h"
#include "main.h"
#include "usbd_hid.h"
#include <cmsis_os2.h>
#include "bsp/delay.h"
#include "bsp/usb_dfu.h"
#include "task/userTask.h"
extern USBD_HandleTypeDef hUsbDeviceFS;  // 外部声明USB设备句柄

extern const uint8_t keymaps[KEYMAP_LAYERS][MATRIX_ROWS][MATRIX_COLS] = {
{
{KC_ESC,  KC_1,    KC_2,   KC_3,  KC_4,  KC_5,   KC_6,   KC_7,   KC_8,   KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC, KC_GRV},
{KC_TAB,  KC_Q,    KC_W,   KC_E,  KC_R,  KC_T,   KC_Y,   KC_U,   KC_I,   KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS, KC_DEL},
{KC_CAPS, KC_A,    KC_S,   KC_D,  KC_F,  KC_G,   KC_H,   KC_J,   KC_K,   KC_L,    KC_SCLN, KC_QUOT, KC_ENTER,KC_NO,   KC_INS},
{KC_LSFT, KC_Z,    KC_X,   KC_C,  KC_V,  KC_B,   KC_N,   KC_M,   KC_COMM,KC_DOT,  KC_SLSH, KC_RSFT, KC_NO,   KC_UP,   KC_SHELL},
{KC_LCTL, KC_LGUI, KC_LALT,KC_NO, KC_NO, KC_SPC, KC_NO,  KC_NO,  KC_NO,  MO_1,    KC_COPY, KC_PSTE, KC_LEFT, KC_DOWN, KC_RGHT}
},
{
{RGB_TOG, KC_F1,  KC_F2,  KC_F3,  KC_F4,  KC_F5,   KC_F6,  KC_F7,  KC_F8,  KC_F9,   KC_F10,   KC_F11,  KC_F12,  KC_NO,    KC_CAPS},
{KC_NO,   KC_NO,  KC_NO,  KC_NO,  KC_NO,  KC_NO,   KC_NO,  KC_DFU,  KC_NO,  KC_NO,   KC_NO,    KC_NO,   KC_NO,   KC_NO,    KC_MUTE},
{KC_NO,   KC_NO,  KC_NO,  KC_NO,  KC_NO,  KC_NO,   KC_NO,  KC_NO,  KC_NO,  KC_NO,   KC_NO,    KC_NO,   KC_RSET, KC_NO,    KC_NO},
{KC_NO,   KC_NO,  KC_NO,  KC_NO,  KC_NO,  KC_NO,   KC_NO,  KC_NO,  KC_NO,  RGB_TYPE,RGB_COLOR,KC_NO,   KC_NO,   KC_VOL_U, KC_NO},
{KC_NO,   KC_NO,  KC_NO,  KC_NO,  KC_NO,  RGB_MOD, KC_NO,  KC_NO,  KC_NO,  KC_NO,   KC_COPY,  KC_PSTE, KC_BRI_D,KC_VOL_D, KC_BRI_U}
}
};

// 每个物理轴在灯带中的编号，-1 表示 PCB 上没有这个轴。
// 轴灯跟随消抖后的按键状态，修改任意一层的键值都不会改变灯的位置。
static constexpr int8_t key_led_index[MATRIX_ROWS][MATRIX_COLS] = {
    { 0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14},
    {15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29},
    {30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, -1, 43},
    {44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, -1, 56, 57},
    {58, 59, 60, -1, -1, 61, -1, -1, -1, 62, 63, 64, 65, 66, 67}
};

// 列和行的数组
uint16_t col_pins[MATRIX_COLS] = {COL0_Pin, COL1_Pin, COL2_Pin, COL3_Pin, COL4_Pin, COL5_Pin, COL6_Pin, 
    COL7_Pin, COL8_Pin, COL9_Pin, COL10_Pin, COL11_Pin, COL12_Pin, COL13_Pin, COL14_Pin};
GPIO_TypeDef* col_ports[MATRIX_COLS] = {COL0_GPIO_Port, COL1_GPIO_Port, COL2_GPIO_Port, COL3_GPIO_Port, COL4_GPIO_Port, 
    COL5_GPIO_Port, COL6_GPIO_Port, COL7_GPIO_Port, COL8_GPIO_Port, COL9_GPIO_Port, COL10_GPIO_Port, COL11_GPIO_Port, 
    COL12_GPIO_Port, COL13_GPIO_Port, COL14_GPIO_Port};
uint16_t row_pins[MATRIX_ROWS] = {ROW0_Pin, ROW1_Pin, ROW2_Pin, ROW3_Pin, ROW4_Pin};
GPIO_TypeDef* row_ports[MATRIX_ROWS] = {ROW0_GPIO_Port, ROW1_GPIO_Port, ROW2_GPIO_Port, ROW3_GPIO_Port, ROW4_GPIO_Port};



KeyScan::KeyScan() {
    for(int i = 0; i < 8; i++) {
        hid_report.buffer[i] = 0;
    }
    memset(&key_buff, 0, sizeof(key_buff));
    memset(&rgb_key, 0, sizeof(rgb_key));
    audio_u.hid_audio.report_id = REPORT_ID_AUDIO;
    audio_u.hid_audio.key = 0;
    bri_u.hid_bri.report_id = REPORT_ID_BRI;
    bri_u.hid_bri.key = 0;
}

// 按键扫描函数
void KeyScan::operator()() {
    Keymap_Snapshot(scan_keys);
    const uint32_t now = HAL_GetTick();
    const uint32_t debounce_ms = 8;
    key_buff.key_count = 0;
    key_buff.fn_pressed = false;  // 每次重新扫描 Fn，松开后取消 DFU 长按
    for (int col = 0; col < MATRIX_COLS; col++) {
        // 设置当前列引脚为高电平
        HAL_GPIO_WritePin(col_ports[col], col_pins[col], GPIO_PIN_SET);
        delay_us(15);  // 列拉高后等行电平稳定，再读取这一列
        // 读取行的状态
        for (int row = 0; row < MATRIX_ROWS; row++) {
            bool pressed = HAL_GPIO_ReadPin(row_ports[row], row_pins[row]) == GPIO_PIN_SET;
            if (pressed != raw_pressed[row][col]) {
                raw_pressed[row][col] = pressed;
                changed_at[row][col] = now;
            }
            // 按下和松开分别消抖，一个键的跳变不会延迟其他键。
            if (now - changed_at[row][col] >= debounce_ms)
                key_press_buffer[row][col] = pressed;

            if (key_press_buffer[row][col])
            {
                if (scan_keys[0][row][col].code == MO_1)
                    key_buff.fn_pressed = true;
                if (key_buff.key_count < sizeof(key_buff.col)) {
                    key_buff.col[key_buff.key_count] = col;
                    key_buff.row[key_buff.key_count++] = row;
                }
            }
        }

        // 恢复当前列引脚为低电平
        HAL_GPIO_WritePin(col_ports[col], col_pins[col], GPIO_PIN_RESET);
        delay_us(30);  // 留时间让行线放电，避免把上一列读成相邻键
    }

    process_and_send_keys();
}

void KeyScan::process_and_send_keys() {
    memset(&hid_report, 0, sizeof(hid_report));
    audio_keys = 0;
    brightness_keys = 0;
    bool dfu_key = false;
    uint8_t keys_index = 0;  // 普通按键的索引
    memset(rgb_key.rgb_array, 0, sizeof(rgb_key.rgb_array));//清空rgb数组
    // 遍历缓冲区中的按键
    for (int i = 0; i < key_buff.key_count; i++) {
        key_binding_t binding = scan_keys[key_buff.fn_pressed][key_buff.row[i]][key_buff.col[i]];
        uint8_t key = binding.code;
        hid_report.report.modifier |= binding.modifiers;  // 同一次报告发送组合键的全部修饰位
        
        if (key == KC_DFU) {
            dfu_key = true;
        }
        else if (key_is_modifier(key)) {
            // 如果是修饰键，将其添加到修饰键字节中
            hid_report.report.modifier |= get_modifier_mask(key);
        } 
        else if(key > KC_CUSTOM)
        {
            process_custom_keys(key,&keys_index);
        }
        else if(key >= RGB_START && key < RGB_NUM) {
            rgb_key.rgb_array[key - RGB_START] = true;
        }
        else{
            // 如果是普通按键，存入报告数组（最多6个按键）
            add_report_key(key, &keys_index);
        }
    }
    // Fn 和 U 同时按满两秒才请求复位，松开任意一个键就重新计时。
    uint32_t now = osKernelGetTickCount();
    if (dfu_key && !dfu_pressed)
        dfu_press_tick = now;
    dfu_pressed = dfu_key;
    if (dfu_pressed && now - dfu_press_tick >= 2U * osKernelGetTickFreq())
        USB_DFU_Request();

    send_report();
    process_rgb();
    update_msg();

}

void KeyScan::update_msg() {
    for (int r = 0; r < MATRIX_ROWS; r++) {
        for (int c = 0; c < MATRIX_COLS; c++) {
            int8_t index = key_led_index[r][c];
            if (index >= 0) {
                msg_key[index] = key_press_buffer[r][c];
            }
        }
    }
    msg_send();
}

void KeyScan::msg_send() {
    osMessageQueueReset(robotStruct.msgq.q_key_press);
    osMessageQueuePut(robotStruct.msgq.q_key_press,msg_key,1,0);
    memset(msg_key,0,sizeof(msg_key));
}

// 短按触发一次，持续按住约 200 个扫描周期后保持按下，由系统处理连调。
static uint8_t RepeatKeys(uint8_t keys, uint16_t *counts, uint8_t count)
{
    uint8_t report = 0;
    for (uint8_t i = 0; i < count; ++i) {
        uint8_t mask = 1U << i;
        if ((keys & mask) == 0) {
            counts[i] = 0;
        } else {
            if (counts[i] < 201) ++counts[i];
            if (counts[i] == 3 || counts[i] == 201) report |= mask;
        }
    }
    return report;
}

void KeyScan::send_report() {
    // 普通键始终走键盘接口，即使电脑只轮询 Boot Keyboard 也能收到松键。
    USBD_HID_SendReport(&hUsbDeviceFS, hid_report.buffer, sizeof(hid_report.buffer));
    audio_u.hid_audio.key = RepeatKeys(audio_keys & 3U, audio_cnt, 2) | (audio_keys & 4U);
    bri_u.hid_bri.key = RepeatKeys(brightness_keys, bri_cnt, 2);
    USBD_HID_SendMediaReport(&hUsbDeviceFS, audio_u.buffer);
    USBD_HID_SendMediaReport(&hUsbDeviceFS, bri_u.buffer);
}

void KeyScan::process_rgb()
{
    for(int i = 0; i < RGB_NUM - RGB_START; i++) {
        if(rgb_key.rgb_array[i]) {
            if(rgb_key.rgb_key_cnt[i] <= 100){
                rgb_key.rgb_key_cnt[i] ++;
            }else if(rgb_key.rgb_key_cnt[i] > 100 && rgb_key.rgb_key_cnt[i] <= 1000){
                osThreadFlagsSet(robotStruct.thread.flash, (1 << i));
                rgb_key.rgb_key_cnt[i] = 1200;
            }else{
                ;
            }
        }
        else {
            rgb_key.rgb_key_cnt[i] = 0;
        }
    }
}

bool KeyScan::key_is_modifier(uint8_t key) {
    return (key >= KC_LCTL && key <= KC_RGUI);
}

uint8_t KeyScan::get_modifier_mask(uint8_t key) {
    switch (key) {
        case KC_LCTL:   return 0x01;
        case KC_LSFT:   return 0x02;
        case KC_LALT:   return 0x04;
        case KC_LGUI:   return 0x08;
        case KC_RCTL:   return 0x10;
        case KC_RSFT:   return 0x20;
        case KC_RALT:   return 0x40;
        case KC_RGUI:   return 0x80;
        default:        return 0x00;
    }
}


// 多个轴可以映射到同一主键。同一个 HID 键值只占一个位置。
void KeyScan::add_report_key(uint8_t key, uint8_t *count) {
    if (key == KC_NO || *count >= sizeof(hid_report.report.keys)) return;
    for (uint8_t i = 0; i < *count; ++i)
        if (hid_report.report.keys[i] == key) return;
    hid_report.report.keys[(*count)++] = key;
}

void KeyScan::process_custom_keys(uint8_t key, uint8_t* index) {
    switch (key)
    {
        case KC_PSTE:
            if(key_buff.fn_pressed) 
                hid_report.report.modifier |= get_modifier_mask(KC_RSFT);
            hid_report.report.modifier |= get_modifier_mask(KC_LCTL);
            add_report_key(KC_V, index);
            break;
        case KC_COPY:
            if(key_buff.fn_pressed) 
                hid_report.report.modifier |= get_modifier_mask(KC_RSFT);
            hid_report.report.modifier |= get_modifier_mask(KC_LCTL);
            add_report_key(KC_C, index);
            break;
        case KC_SHELL:
            hid_report.report.modifier |= get_modifier_mask(KC_LALT);
            hid_report.report.modifier |= get_modifier_mask(KC_LCTL);
            add_report_key(KC_T, index);
            break;
        case KC_RSET:
            HAL_NVIC_SystemReset();
            break;
        case KC_VOL_D:
            audio_keys |= 0x02;
            break;
        case KC_VOL_U:
            audio_keys |= 0x01;
            break;
        case KC_MUTE:
            audio_keys |= 0x04;
            break;
        case KC_BRI_D:
            brightness_keys |= 0x02;
            break;
        case KC_BRI_U:
            brightness_keys |= 0x01;
            break;
        default:
            break;
    }
}


//test  =========```````````````` \\\\\\\\\`  -=-=-=-=-=-=-========
//===wwwwwwwwwwwwwww===qqqq
//========qqqqqweee
//===============
//

