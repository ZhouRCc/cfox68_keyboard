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
 
/**
 * \brief 将灯效配置写入独立的 Sector 5。
 * \param Addr 配置区首地址
 * \param source 配置数据，每四字节为一项
 * \param length 数据字节数
 */
HAL_StatusTypeDef FlashDrv_Write(uint32_t Addr, uint8_t *source, uint32_t length)
{
    if (Addr != ADDR_FLASH_SECTOR_5 || source == NULL ||
        length == 0U || (length & 3U) != 0U || length > 128U * 1024U)
        return HAL_ERROR;

    HAL_StatusTypeDef status = HAL_FLASH_Unlock();
    if (status != HAL_OK)
        return status;

    // 只擦除灯效扇区，不能影响 Bootloader 或键盘固件。
    FLASH_EraseInitTypeDef erase = {
        .TypeErase = FLASH_TYPEERASE_SECTORS,
        .Sector = FLASH_SECTOR_5,
        .NbSectors = 1,
        .VoltageRange = FLASH_VOLTAGE_RANGE_3,
    };
    uint32_t sector_error;
    status = HAL_FLASHEx_Erase(&erase, &sector_error);
    for (uint32_t i = 0; i < length && status == HAL_OK; i += 4U)
    {
        uint32_t word;
        memcpy(&word, source + i, sizeof(word));
        status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, Addr + i, word);
    }
    HAL_FLASH_Lock();
    FLASH_FlushCaches();

    return status;
}

uint32_t FlashDrv_read(uint32_t Addr, uint8_t *source, uint32_t length)
{
    uint32_t i;
    
    for ( i = 0; i < length; i++)
    {
        source[i] =  *(__IO uint8_t *)(Addr + i);
    }
 
    return  1;
}

uint32_t Find_Last_NonEmpty_Address(uint32_t startAddr, uint32_t endAddr)
{
    uint32_t currentAddr = startAddr;  // 从起始地址开始遍历
    uint32_t lastNonEmptyAddr = 0xFFFFFFFF;  // 初始化为无效地址，表示没有非空地址

    while (currentAddr < endAddr) {
        uint32_t data = *(__IO uint32_t *)currentAddr;  // 读取当前地址的32位数据

        if (data != 0xFFFFFFFF) {  // 如果当前地址的内容不是空的（0xFFFFFFFF代表擦除后的空状态）
            lastNonEmptyAddr = currentAddr;  // 更新最后一个非空地址
        }
        currentAddr += 4;  // 每次递增4，确保32位对齐
    }
    if(lastNonEmptyAddr == 0xFFFFFFFF){
        lastNonEmptyAddr = startAddr;
    }

    return lastNonEmptyAddr;  // 返回最后一个非空地址
}

uint32_t Read_Flash_Uint32(uint32_t address)
{
    // 读取指定地址的 uint32_t 数据
    return *(__IO uint32_t *)address;
}
 

/* End of this file */