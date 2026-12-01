#include "device/ws2812b.h"
#include "task/userTask.h"
#include <string.h>

static volatile bool transmitting;
static constexpr unsigned reset_words = 64;
static constexpr unsigned ws_high = 59, ws_low = 29;

static uint32_t pixel(const uint8_t *rgb, uint8_t level)
{
    unsigned sum = rgb[0] + rgb[1] + rgb[2];
    if (!sum || !level) return 0;
    unsigned peak = rgb[0] > rgb[1] ? rgb[0] : rgb[1];
    if (rgb[2] > peak) peak = rgb[2];
    // RGB 同比例缩小，混白时还要限制三通道之和。最后向下取整。
    unsigned gain = LIGHT_CHANNEL_MAX, divisor = 255;
    if (LIGHT_CHANNEL_MAX * sum > LIGHT_SUM_MAX * peak) {
        gain = LIGHT_SUM_MAX * peak;
        divisor *= sum;
    }
    const unsigned r = (rgb[0] * gain / divisor) * level / 255;
    const unsigned g = (rgb[1] * gain / divisor) * level / 255;
    const unsigned b = (rgb[2] * gain / divisor) * level / 255;
    return (g << 16) | (r << 8) | b; // 灯带发送顺序为 GRB
}

void WS2812::wsLoop()
{
    Lighting_Snapshot(&config);
    osMessageQueueGet(robotStruct.msgq.q_key_press, pressed, nullptr, 0);
    const uint32_t now = HAL_GetTick();
    const int indicator = Lighting_Indicator(now);
    // 每 20 ms 一级，两组灯共用呼吸相位；逐键颜色仅替换轴灯的基础色。
    unsigned step = (now / 20) % 102;
    const uint8_t breath = (step <= 51 ? step : 102-step) * 5;
    uint32_t frame[LED_NUM];
    for (unsigned i = 0; i < LED_NUM; ++i) {
        const int type = i < KEY_NUM ? LED_Z : LED_D;
        const light_group_t &group = config.group[type];
        const uint8_t *rgb = group.rgb;
        uint8_t level = group.mode == MODE_BREATH ? breath : 255;
        if (type == LED_Z) {
            if (config.mask[i/8] & (1U << (i%8))) rgb = config.colors[i];
            if (pressed[i]) press_pram.remaining[i] = press_pram.press_delay;
            else if (press_pram.remaining[i]) --press_pram.remaining[i];
            if (group.mode == MODE_PRESS && !pressed[i] && !press_pram.remaining[i]) level = 0;
        }
        if (!group.on || indicator == type) level = 0;
        frame[i] = pixel(rgb, level);
    }
    // DMA 占用期间不改 pwm_data；下一轮会按最新配置重算整帧。
    if (transmitting || (sent && memcmp(last_color, frame, sizeof(frame)) == 0)) return;
    for (unsigned i = 0; i < LED_NUM; ++i)
        for (unsigned bit = 0; bit < 24; ++bit)
            pwm_data[reset_words + i*24 + bit] = frame[i] & (1U << (23-bit)) ? ws_high : ws_low;
    transmitting = true;
    if (HAL_TIM_PWM_Start_DMA(&htim2, TIM_CHANNEL_4, pwm_data, sizeof(pwm_data)/sizeof(*pwm_data)) == HAL_OK) {
        memcpy(last_color, frame, sizeof(frame));
        sent = true;
    } else {
        transmitting = false;
    }
}

void HAL_TIM_PWM_PulseFinishedCallback(TIM_HandleTypeDef *htim)
{
    if (htim == &htim2) {
        HAL_TIM_PWM_Stop_DMA(htim, TIM_CHANNEL_4);
        transmitting = false;
    }
}


