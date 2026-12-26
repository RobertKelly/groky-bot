#include "ota_flags.h"

#include <stddef.h>

void ota_flags_init(ota_flags_t *f)
{
    if (f == NULL) {
        return;
    }
    atomic_store(&f->status, OTA_STAGE_IDLE);
    atomic_store(&f->bits, 0);
    atomic_store(&f->auto_apply, false);
    atomic_store(&f->progress, -1);
    atomic_store(&f->flashing, false);
}

void ota_flags_publish(ota_flags_t *f, const ota_stage_t *s, int progress, bool flashing)
{
    bool busy;
    bool staged;

    if (f == NULL) {
        return;
    }
    if (s == NULL) {
        ota_flags_init(f);
        atomic_store(&f->progress, progress);
        atomic_store(&f->flashing, flashing);
        return;
    }
    busy = ota_stage_busy(s);
    staged = ota_stage_ready(s);
    atomic_store(&f->bits, (busy ? OTA_FLAG_BUSY : 0) | (staged ? OTA_FLAG_STAGED : 0));
    atomic_store(&f->status, (int)s->status);
    atomic_store(&f->auto_apply, s->auto_apply != 0);
    atomic_store(&f->progress, progress);
    atomic_store(&f->flashing, flashing);
}

int ota_flags_bits(const ota_flags_t *f)
{
    return f != NULL ? atomic_load(&f->bits) : 0;
}

bool ota_flags_busy(const ota_flags_t *f)
{
    return (ota_flags_bits(f) & OTA_FLAG_BUSY) != 0;
}

bool ota_flags_staged(const ota_flags_t *f)
{
    return (ota_flags_bits(f) & OTA_FLAG_STAGED) != 0;
}

bool ota_flags_auto_apply(const ota_flags_t *f)
{
    return f != NULL && atomic_load(&f->auto_apply);
}

bool ota_flags_flashing(const ota_flags_t *f)
{
    return f != NULL && atomic_load(&f->flashing);
}

int ota_flags_progress(const ota_flags_t *f)
{
    return f != NULL ? atomic_load(&f->progress) : -1;
}

ota_stage_status_t ota_flags_status(const ota_flags_t *f)
{
    if (f == NULL) {
        return OTA_STAGE_IDLE;
    }
    return (ota_stage_status_t)atomic_load(&f->status);
}
