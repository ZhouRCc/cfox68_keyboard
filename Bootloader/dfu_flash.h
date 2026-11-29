#ifndef DFU_FLASH_H
#define DFU_FLASH_H

#include <stdbool.h>
#include <stdint.h>

bool DFU_FlashAppValid(void);
bool DFU_FlashErase(uint32_t addr);
bool DFU_FlashWrite(uint32_t addr, const uint8_t *data, uint16_t length);
void DFU_FlashRead(uint32_t addr, uint8_t *data, uint16_t length);
bool DFU_FlashFinish(void);

#endif
