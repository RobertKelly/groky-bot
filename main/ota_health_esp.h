#pragma once

#include <stdbool.h>

void ota_health_boot(void);
void ota_health_load(void);
bool ota_health_watch(void);
void ota_health_note_http(bool up);
void ota_health_note_valid(void);
const char *ota_health_image_state(void);
bool ota_health_pending_verify(void);
void ota_health_need_tailnet(bool on);
const char *ota_health_last_rollback(void);
