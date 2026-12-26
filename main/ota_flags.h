#pragma once

#include <stdatomic.h>
#include <stdbool.h>

#include "ota_stage.h"

#define OTA_FLAG_BUSY 1
#define OTA_FLAG_STAGED 2

typedef struct {
    atomic_int status;
    atomic_int bits;
    atomic_bool auto_apply;
    atomic_int progress;
    atomic_bool flashing;
} ota_flags_t;

void ota_flags_init(ota_flags_t *f);
void ota_flags_publish(ota_flags_t *f, const ota_stage_t *s, int progress, bool flashing);
int ota_flags_bits(const ota_flags_t *f);
bool ota_flags_busy(const ota_flags_t *f);
bool ota_flags_staged(const ota_flags_t *f);
bool ota_flags_auto_apply(const ota_flags_t *f);
bool ota_flags_flashing(const ota_flags_t *f);
int ota_flags_progress(const ota_flags_t *f);
ota_stage_status_t ota_flags_status(const ota_flags_t *f);
