#pragma once
#include "module/lighting.h"
#include "tim.h"

#define LED_NUM 74
class WS2812 {
public:
    void wsLoop();
private:
    // 灯链前 68 颗是轴灯，最后 6 颗是底灯。每个物理轴有独立的余亮计数。
    struct {
        uint16_t press_delay = 520;
        uint16_t remaining[KEY_NUM] = {};
    } press_pram;
    msg_key_t pressed = {};
    light_config_t config = {};
    uint32_t last_color[LED_NUM] = {};
    uint32_t pwm_data[64 + 24 * LED_NUM + 1] = {};
    bool sent = false;
};




