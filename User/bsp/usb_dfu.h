#ifndef USB_DFU_H
#define USB_DFU_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DFU_APP_START       0x08008000U  // Sector 2，键盘固件起始地址
#define DFU_APP_END         0x08020000U  // Sector 5，灯效配置起始地址

/**
 * \brief 写入升级请求并复位，由 Bootloader 接管。
 */
void USB_DFU_Request(void);

/**
 * \brief 读取并清除本次软件复位的升级请求。
 */
bool USB_DFU_TakeRequest(void);

#ifdef __cplusplus
}
#endif

#endif
