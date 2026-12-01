/* USER CODE BEGIN Header */
/**
 ******************************************************************************
 * File Name        :  FlashDrv.c
 * Description      :  falsh driver base on stm32f446
 ******************************************************************************
 * @attention
 *
* COPYRIGHT:    Copyright (c) 2024  tangminfei2013@126.com
* DATE:         JUL 05th, 2024
 ******************************************************************************
 */
/* USER CODE END Header */
#include "FlashDrv.h"
#include "stdint.h"
#include <string.h>
 
const uint8_t *FlashDrv_Data(void)
{
    return (const uint8_t *)ADDR_FLASH_SECTOR_5;
}

bool FlashDrv_Erase(void)
{
    FLASH_EraseInitTypeDef erase = {
        .TypeErase = FLASH_TYPEERASE_SECTORS, .Sector = FLASH_SECTOR_5,
        .NbSectors = 1, .VoltageRange = FLASH_VOLTAGE_RANGE_3,
    };
    uint32_t error;
    if (HAL_FLASH_Unlock() != HAL_OK) return false;
    HAL_StatusTypeDef result = HAL_FLASHEx_Erase(&erase, &error);
    HAL_FLASH_Lock();
    FLASH_FlushCaches();
    return result == HAL_OK;
}

bool FlashDrv_Program(uint32_t offset, const void *data, uint32_t length)
{
    if ((offset | length) & 3U || offset > SETTINGS_CAPACITY || length > SETTINGS_CAPACITY - offset)
        return false;
    if (HAL_FLASH_Unlock() != HAL_OK) return false;
    HAL_StatusTypeDef result = HAL_OK;
    for (uint32_t i = 0; i < length && result == HAL_OK; i += 4) {
        uint32_t word;
        memcpy(&word, (const uint8_t *)data + i, sizeof(word));
        result = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, ADDR_FLASH_SECTOR_5 + offset + i, word);
    }
    HAL_FLASH_Lock();
    FLASH_FlushCaches();
    return result == HAL_OK && memcmp(FlashDrv_Data() + offset, data, length) == 0;
}
