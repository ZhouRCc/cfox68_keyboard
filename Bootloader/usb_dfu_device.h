#ifndef USB_DFU_DEVICE_H
#define USB_DFU_DEVICE_H

#include <stdbool.h>

void DFU_USB_Start(void);
void DFU_USB_Stop(void);
bool DFU_USB_Poll(void);

#endif
