#include "device/ws2812b.h"
#include "task/userTask.h"
#include <string.h>

static volatile bool transmitting;
static constexpr unsigned reset_words = 64;
static constexpr unsigned ws_high = 59, ws_low = 29;

// 网页 HEX 为 sRGB 编码。按 sRGB 反传递函数换算为 0~4095 的线性光强，
// 用查表避免 RGB 任务每帧计算幂函数，暗色的通道比例也能保留到最后一步。
static constexpr uint16_t srgb_linear[256] = {
       0,    1,    2,    4,    5,    6,    7,    9,   10,   11,   12,   14,   15,   16,   18,   20,
      21,   23,   25,   27,   29,   31,   33,   35,   37,   40,   42,   45,   48,   50,   53,   56,
      59,   62,   66,   69,   72,   76,   79,   83,   87,   91,   95,   99,  103,  107,  112,  116,
     121,  126,  131,  136,  141,  146,  151,  156,  162,  168,  173,  179,  185,  191,  197,  204,
     210,  216,  223,  230,  237,  244,  251,  258,  265,  273,  280,  288,  296,  304,  312,  320,
     329,  337,  346,  354,  363,  372,  381,  390,  400,  409,  419,  428,  438,  448,  458,  469,
     479,  490,  500,  511,  522,  533,  544,  555,  567,  578,  590,  602,  614,  626,  639,  651,
     664,  676,  689,  702,  715,  728,  742,  755,  769,  783,  797,  811,  825,  840,  854,  869,
     884,  899,  914,  929,  945,  960,  976,  992, 1008, 1024, 1041, 1057, 1074, 1091, 1108, 1125,
    1142, 1159, 1177, 1195, 1213, 1231, 1249, 1267, 1286, 1304, 1323, 1342, 1361, 1381, 1400, 1420,
    1440, 1459, 1480, 1500, 1520, 1541, 1562, 1582, 1603, 1625, 1646, 1668, 1689, 1711, 1733, 1755,
    1778, 1800, 1823, 1846, 1869, 1892, 1916, 1939, 1963, 1987, 2011, 2035, 2059, 2084, 2109, 2133,
    2159, 2184, 2209, 2235, 2260, 2286, 2312, 2339, 2365, 2392, 2419, 2446, 2473, 2500, 2527, 2555,
    2583, 2611, 2639, 2668, 2696, 2725, 2754, 2783, 2812, 2841, 2871, 2901, 2931, 2961, 2991, 3022,
    3052, 3083, 3114, 3146, 3177, 3209, 3240, 3272, 3304, 3337, 3369, 3402, 3435, 3468, 3501, 3535,
    3568, 3602, 3636, 3670, 3705, 3739, 3774, 3809, 3844, 3879, 3915, 3950, 3986, 4022, 4059, 4095,
};

static uint32_t pixel(const uint8_t *rgb, uint8_t level)
{
    unsigned peak = rgb[0] > rgb[1] ? rgb[0] : rgb[1];
    if (rgb[2] > peak) peak = rgb[2];
    if (!peak || !level) return 0;
    const unsigned red = srgb_linear[rgb[0]], green = srgb_linear[rgb[1]], blue = srgb_linear[rgb[2]];
    const unsigned sum = red + green + blue;
    const unsigned linear_peak = srgb_linear[peak];
    // 混色按线性光强分配；亮度滑条仍用原 RGB 最大通道，动画最后等比缩放。
    unsigned gain = LIGHT_CHANNEL_MAX * peak, divisor = 255 * linear_peak;
    if (LIGHT_CHANNEL_MAX * sum > LIGHT_SUM_MAX * linear_peak) {
        gain = LIGHT_SUM_MAX * peak;
        divisor = 255 * sum;
    }
    const unsigned r = (red * gain / divisor) * level / 255;
    const unsigned g = (green * gain / divisor) * level / 255;
    const unsigned b = (blue * gain / divisor) * level / 255;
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


