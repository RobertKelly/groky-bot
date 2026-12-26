#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

void ota_update_init(void);

typedef struct {
    const char *url;
    const char *common_name;
    bool tailnet_only;
    bool auto_apply;
    void (*before_restart)(void);
} ota_update_opts_t;

esp_err_t ota_update_start_opts(const ota_update_opts_t *opts);
esp_err_t ota_update_stage_begin(size_t image_size, bool auto_apply);
esp_err_t ota_update_stage_write(const void *data, size_t len);
esp_err_t ota_update_stage_finish(const uint8_t sha256[32]);
void ota_update_stage_abort(void);
esp_err_t ota_update_apply(void);
void ota_update_discard(void);
size_t ota_update_slot_bytes(void);
bool ota_update_layout_ok(void);
bool ota_update_busy(void);
bool ota_update_staged(void);
bool ota_update_auto_apply(void);
bool ota_update_flashing(void);
bool ota_update_holds_screen(void);
int ota_update_progress(void);
int ota_update_stage_json(char *out, size_t cap);
const char *ota_update_stage_status(void);
const char *ota_update_last_error(void);
void ota_update_note_error(const char *why);
void ota_update_set_prompt(void (*prompt)(void));
void ota_update_set_dismiss(void (*dismiss)(void));
void ota_update_restart_after_reply(void);
