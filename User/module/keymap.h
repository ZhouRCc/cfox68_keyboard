#pragma once
#include "device/settings.h"

#ifdef __cplusplus
extern "C" {
#endif
#define KEYMAP_REPORT_SIZE 40
void Keymap_Init(void);
void Keymap_Snapshot(keymap_t dest);
void Keymap_Request(const uint8_t *packet);
void Keymap_Reply(uint8_t *packet);
void Keymap_Poll(void);
#ifdef __cplusplus
}
#endif
