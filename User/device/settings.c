#include "device/settings.h"
#include "device/FlashDrv.h"
#include <string.h>

// 前 8 字节保留给旧版灯效。新记录从偏移 16 开始，按 16 字节边界追加。
// 首字含格式版本和类型；随后是 CRC32、数据，最后才写完成标记。
#define JOURNAL_START 16U
#define TAG_V1 0x43460100U
#define COMMIT 0x53415645U
_Static_assert(sizeof(keymap_t) == 300 && WS_FLASH_LENGTH == 8, "update settings format version");
static uint32_t next_offset;
static uint8_t light[WS_FLASH_LENGTH];
static keymap_t keys;
static bool valid[2];
static bool needs_rebuild;

static size_t payload_size(settings_type_t type)
{
    return type == SETTINGS_LIGHT ? sizeof(light) : sizeof(keys);
}

static void *cached(settings_type_t type)
{
    return type == SETTINGS_LIGHT ? (void *)light : (void *)keys;
}

static uint32_t record_size(size_t length)
{
    return (12U + length + 15U) & ~15U;
}

static uint32_t crc32(const uint8_t *data, size_t length)
{
    uint32_t crc = UINT32_MAX;
    while (length--) {
        crc ^= *data++;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xEDB88320U : 0U);
    }
    return ~crc;
}

void Settings_Init(void)
{
    const uint8_t *base = FlashDrv_Data();
    memset(valid, 0, sizeof(valid));
    needs_rebuild = false;
    memcpy(light, base, sizeof(light));
    uint64_t legacy;
    memcpy(&legacy, light, sizeof(legacy));
    valid[SETTINGS_LIGHT] = legacy != UINT64_MAX;
    next_offset = JOURNAL_START;
    for (uint32_t pos = JOURNAL_START; pos + 16U <= SETTINGS_CAPACITY; ) {
        uint32_t tag;
        memcpy(&tag, base + pos, 4);
        if (tag != TAG_V1 && tag != (TAG_V1 + SETTINGS_KEYS)) {
            // 首字编程中掉电也可能留下半写的数据，跳过用过的槽。
            for (unsigned i = 0; i < 16; ++i)
                if (base[pos+i] != 0xff) next_offset = pos + 16U;
            pos += 16U;
            continue;
        }
        settings_type_t type = (settings_type_t)(tag - TAG_V1);
        size_t length = payload_size(type);
        uint32_t span = record_size(length);
        if (span > SETTINGS_CAPACITY - pos) {
            next_offset = SETTINGS_CAPACITY;
            break;
        }
        uint32_t check, done;
        memcpy(&check, base + pos + 4, 4);
        memcpy(&done, base + pos + 8 + length, 4);
        if (done == COMMIT && check == crc32(base + pos + 8, length)) {
            memcpy(cached(type), base + pos + 8, length);
            valid[type] = true;
        }
        pos += span;
        next_offset = pos;
    }
}

bool Settings_Read(settings_type_t type, void *data)
{
    if (!valid[type]) return false;
    memcpy(data, cached(type), payload_size(type));
    return true;
}

static bool append(settings_type_t type, const void *data)
{
    const size_t length = payload_size(type);
    uint32_t header[] = {TAG_V1 + type, crc32(data, length)};
    uint32_t done = COMMIT;
    uint32_t offset = next_offset;
    next_offset += record_size(length); // 本次失败也不复用半写的槽
    return FlashDrv_Program(offset, header, sizeof(header)) &&
           FlashDrv_Program(offset + 8, data, length) &&
           FlashDrv_Program(offset + 8 + length, &done, sizeof(done));
}

bool Settings_Save(settings_type_t type, const void *data)
{
    size_t length = payload_size(type);
    if (!needs_rebuild && valid[type] && memcmp(cached(type), data, length) == 0)
        return true;
    if (needs_rebuild || record_size(length) > SETTINGS_CAPACITY - next_offset) {
        // 单扇区整理时，先把另一类有效配置从 RAM 写回，再提交本次配置。
        needs_rebuild = true;
        if (!FlashDrv_Erase()) return false;
        next_offset = JOURNAL_START;
        settings_type_t other = type == SETTINGS_LIGHT ? SETTINGS_KEYS : SETTINGS_LIGHT;
        if (valid[other] && !append(other, cached(other))) return false;
        if (!append(type, data)) return false;
        needs_rebuild = false;
    } else if (!append(type, data)) {
        return false;
    }
    memcpy(cached(type), data, length);
    valid[type] = true;
    return true;
}
