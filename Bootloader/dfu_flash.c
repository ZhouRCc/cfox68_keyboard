#include "dfu_flash.h"
#include "bsp/usb_dfu.h"
#include "stm32f4xx_hal.h"
#include <string.h>

static const uint32_t sector_addr[] = {
    DFU_APP_START, 0x0800C000U, 0x08010000U, DFU_APP_END
};
static uint8_t sectors_erased;
static uint32_t write_addr;
static uint32_t app_stack = UINT32_MAX;

extern uint32_t _estack;

static bool App_VectorValid(uint32_t stack, uint32_t reset)
{
    return stack == (uint32_t)&_estack && (reset & 1U) != 0 &&
           reset >= DFU_APP_START && reset < DFU_APP_END;
}

bool DFU_FlashAppValid(void)
{
    const uint32_t *vector = (const uint32_t *)DFU_APP_START;
    return App_VectorValid(vector[0], vector[1]);
}

/**
 * \brief 只擦除键盘固件扇区。先擦除第一个扇区，使中断的升级留在 DFU。
 */
bool DFU_FlashErase(uint32_t addr)
{
    uint32_t index = 0;
    while (index < 3U && addr >= sector_addr[index + 1U])
        ++index;

    if (addr < DFU_APP_START || index == 3U || (index != 0U && (sectors_erased & 1U) == 0U))
        return false;
    if (index != 0U && sector_addr[index] < write_addr)
        return false;  // 已经写过的区域不可在本轮再次擦除

    FLASH_EraseInitTypeDef erase = {
        .TypeErase = FLASH_TYPEERASE_SECTORS,
        .Sector = FLASH_SECTOR_2 + index,
        .NbSectors = 1,
        .VoltageRange = FLASH_VOLTAGE_RANGE_3,
    };
    uint32_t sector_error;
    if (HAL_FLASH_Unlock() != HAL_OK)
        return false;

    HAL_StatusTypeDef status = HAL_FLASHEx_Erase(&erase, &sector_error);
    HAL_FLASH_Lock();
    if (status != HAL_OK)
        return false;

    if (index == 0U)
    {
        sectors_erased = 0;
        write_addr = DFU_APP_START;
        app_stack = UINT32_MAX;
    }
    sectors_erased |= 1U << index;
    return true;
}

/**
 * \brief 按顺序写入数据，首个向量字留到升级完成后再写。
 */
bool DFU_FlashWrite(uint32_t addr, const uint8_t *data, uint16_t length)
{
    if (addr != write_addr || addr < DFU_APP_START || addr >= DFU_APP_END ||
        length == 0 || length > DFU_APP_END - addr)
        return false;

    uint32_t end = addr + length;
    for (uint32_t i = 0; i < 3U; ++i)
    {
        if (addr < sector_addr[i + 1U] && end > sector_addr[i] &&
            (sectors_erased & (1U << i)) == 0U)
            return false;
    }

    if (addr == DFU_APP_START)
    {
        uint32_t stack;
        uint32_t reset;
        if (length < 8U)
            return false;
        memcpy(&stack, data, sizeof(stack));
        memcpy(&reset, data + 4, sizeof(reset));
        if (!App_VectorValid(stack, reset))
            return false;
        app_stack = stack;
        addr += 4U;
        data += 4U;
    }

    if (HAL_FLASH_Unlock() != HAL_OK)
        return false;

    const uint32_t verify_addr = addr;
    const uint8_t *verify_data = data;
    HAL_StatusTypeDef status = HAL_OK;
    while (addr < end && status == HAL_OK)
    {
        if ((addr & 3U) == 0U && end - addr >= 4U)
        {
            uint32_t word;
            memcpy(&word, data, sizeof(word));
            status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, addr, word);
            addr += 4U;
            data += 4U;
        }
        else
        {
            status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_BYTE, addr++, *data++);
        }
    }
    HAL_FLASH_Lock();
    FLASH_FlushCaches();

    // 每包回读相同的字节，校验通过后再允许写下一包。
    if (status == HAL_OK && memcmp((const void *)verify_addr, verify_data, end - verify_addr) != 0)
        status = HAL_ERROR;

    if (status == HAL_OK)
        write_addr = end;
    else
        write_addr = 0;  // 写失败后必须从擦除第一个固件扇区重新开始
    return status == HAL_OK;
}

void DFU_FlashRead(uint32_t addr, uint8_t *data, uint16_t length)
{
    memcpy(data, (const void *)addr, length);
    // 校验时把尚未提交的向量字也返回给电脑。
    if (addr < DFU_APP_START + 4U && app_stack != UINT32_MAX)
    {
        const uint8_t *stack = (const uint8_t *)&app_stack;
        uint32_t offset = addr - DFU_APP_START;
        for (uint32_t i = 0; i < length && offset + i < 4U; ++i)
            data[i] = stack[offset + i];
    }
}

bool DFU_FlashFinish(void)
{
    if (DFU_FlashAppValid())
        return true;  // 未开始写入时，主机也可以请求退出升级

    const uint32_t reset = *(const uint32_t *)(DFU_APP_START + 4U);
    if (!App_VectorValid(app_stack, reset) || write_addr < DFU_APP_START + 8U ||
        (reset & ~1U) >= write_addr)
        return false;

    if (HAL_FLASH_Unlock() != HAL_OK)
        return false;
    HAL_StatusTypeDef status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, DFU_APP_START, app_stack);
    HAL_FLASH_Lock();
    FLASH_FlushCaches();
    return status == HAL_OK && DFU_FlashAppValid();
}
