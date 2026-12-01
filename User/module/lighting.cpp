#include "module/lighting.h"
#include "device/settings.h"
#include "main.h"
#include <string.h>

// Flash 任务负责配置和保存，RGB 任务每帧只拿一次显示快照。
static light_config_t active, durable, staged, baseline;
static uint32_t owner, changed_at, blink_start;
static bool dirty, blinking;
static unsigned selected, palette_index;
static const uint32_t palette[] = {0x300030,0x301520,0x243020,0x151200,0x202020,0x300000,0x003000,0x000030};
static void relative_color(uint8_t *rgb)
{
    // 旧记录和程序预设使用灯带原始值。低亮颜色按固定量程换算，超量程保留色相。
    unsigned scale = LIGHT_CHANNEL_MAX;
    for (unsigned ch = 0; ch < 3; ++ch)
        if (rgb[ch] > scale) scale = rgb[ch];
    for (unsigned ch = 0; ch < 3; ++ch)
        rgb[ch] = (rgb[ch] * 255U + scale-1) / scale;
}

static void set_rgb(light_group_t &group, uint32_t color)
{
    group.rgb[0] = color >> 16;
    group.rgb[1] = color >> 8;
    group.rgb[2] = color;
}

static bool valid(const light_config_t &config)
{
    return config.group[LED_Z].mode <= MODE_PRESS && config.group[LED_D].mode <= MODE_LIGHT &&
           config.group[0].on <= 1 && config.group[1].on <= 1 &&
           !(config.mask[8] & 0xf0) && !config.reserved;
}

static void display(const light_config_t &config)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    active = config;
    __set_PRIMASK(mask);
}

void Lighting_Snapshot(light_config_t *dest)
{
    *dest = active; // 只有更高优先级的 RGB 任务读取，写入期间屏蔽抢占
}

void Lighting_Init(void)
{
    if (Settings_Read(SETTINGS_RGB_RELATIVE, &durable) && valid(durable)) {
        display(durable);
        return;
    }
    if (!Settings_Read(SETTINGS_RGB, &durable) || !valid(durable)) {
        uint32_t old[2] = {UINT32_MAX, UINT32_MAX};
        Settings_Read(SETTINGS_LIGHT, old);
        durable = {};
        for (unsigned i = 0; i < LED_TYPE_NUM; ++i) {
            auto &g = durable.group[i];
            unsigned mode = (old[i] >> 4) & 15U;
            g.mode = mode <= MODE_PRESS ? mode : (unsigned)MODE_LIGHT;
            if (i == LED_D && g.mode == MODE_PRESS) g.mode = MODE_LIGHT;
            g.on = mode <= MODE_PRESS ? old[i] & 1U : 1U;
            set_rgb(g, mode <= MODE_PRESS ? old[i] >> 8 : palette[0]);
        }
    }
    for (unsigned i = 0; i < KEY_NUM; ++i)
        if (durable.mask[i/8] & (1U << (i%8))) relative_color(durable.colors[i]);
    for (auto &group : durable.group)
        relative_color(group.rgb);
    display(durable);
}

void Lighting_Hotkeys(uint32_t flags, uint32_t now)
{
    if (flags & (1U << (RGB_TYPE-RGB_START))) {
        selected ^= 1;
        blink_start = now;
        blinking = true;
    }
    if (blinking && now - blink_start >= 3000) blinking = false;
    auto &g = durable.group[selected];
    if (flags & 7U) {
        // 快捷键基于应保存的设置修改，不把网页试色带进延时保存。
        if (flags & (1U << (RGB_TOG-RGB_START))) g.on ^= 1;
        if (flags & (1U << (RGB_MOD-RGB_START))) {
            auto &axis = durable.group[LED_Z]; // 保留 Fn+Space 切换轴灯模式
            axis.mode = (axis.mode + 1) % 3;
        }
        if (flags & (1U << (RGB_COLOR-RGB_START))) {
            set_rgb(g, palette[palette_index]);
            relative_color(g.rgb);
            palette_index = (palette_index + 1) % 8;
        }
        display(durable);
        owner = 0; // 网页需重读，防止用旧副本覆盖快捷键修改
        dirty = true;
        changed_at = now;
    }
    if (dirty && now - changed_at >= 2000) {
        dirty = !Settings_Save(SETTINGS_RGB_RELATIVE, &durable);
        changed_at = now;
    }
}

int Lighting_Indicator(uint32_t now)
{
    if (!blinking || (now-blink_start)/500 >= 6 || ((now-blink_start)/500)%2 == 0) return -1;
    return selected;
}

uint8_t Lighting_Command(uint8_t op, uint8_t page, uint32_t token, uint8_t *data)
{
    // 分页试色：完整配置通过校验后才发布；会话开始或保存时记下撤销点。
    if (op == LIGHT_OPEN && token) {
        owner = token;
        baseline = staged = active;
        return 0;
    }
    if (!owner || owner != token) return 5;
    if (op == LIGHT_READ || op == LIGHT_WRITE) {
        if (page >= sizeof(staged)/32) return 2;
        uint8_t *block = (uint8_t *)&staged + page*32;
        if (op == LIGHT_READ) memcpy(data, block, 32);
        else memcpy(block, data, 32);
        return 0;
    }
    if (op == LIGHT_UNDO) {
        staged = baseline;
    } else {
        if ((op != LIGHT_PREVIEW && op != LIGHT_SAVE) || !valid(staged)) return 2;
        if (op == LIGHT_SAVE) {
            if (!Settings_Save(SETTINGS_RGB_RELATIVE, &staged)) return 4;
            durable = baseline = staged;
            dirty = false;
        }
    }
    display(staged);
    return 0;
}
