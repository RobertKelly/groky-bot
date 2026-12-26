#include "flash_prof.h"

#include <stdatomic.h>

#include "esp_flash.h"
#include "esp_attr.h"
#include "esp_timer.h"

/* Linker wraps (--wrap) of the flash driver calls. Every explicit flash
 * read (LittleFS, NVS, partitions) and every write or erase passes here,
 * so the audio loop can say whether flash activity overlapped a stall.
 * Code and data fetched through the cache are not counted.
 *
 * The wrappers, enter() and leave() live in IRAM and touch only internal
 * RAM and esp_timer_get_time() (IRAM), so a call made while the flash
 * cache is disabled cannot fault on fetching them. */

static atomic_uint s_reads;
static atomic_uint s_writes;
static atomic_uint s_busy_us;
static atomic_uint s_depth;

esp_err_t __real_esp_flash_read(esp_flash_t *chip, void *buffer, uint32_t address, uint32_t length);
esp_err_t __real_esp_flash_write(esp_flash_t *chip, const void *buffer, uint32_t address, uint32_t length);
esp_err_t __real_esp_flash_erase_region(esp_flash_t *chip, uint32_t start, uint32_t len);

static int64_t IRAM_ATTR enter(void)
{
    atomic_fetch_add(&s_depth, 1);
    return esp_timer_get_time();
}

static void IRAM_ATTR leave(int64_t t0)
{
    int64_t d = esp_timer_get_time() - t0;
    if (d > 0) {
        atomic_fetch_add(&s_busy_us, (unsigned)d);
    }
    atomic_fetch_sub(&s_depth, 1);
}

esp_err_t IRAM_ATTR __wrap_esp_flash_read(esp_flash_t *chip, void *buffer, uint32_t address, uint32_t length)
{
    int64_t t0 = enter();
    atomic_fetch_add(&s_reads, 1);
    esp_err_t err = __real_esp_flash_read(chip, buffer, address, length);
    leave(t0);
    return err;
}

esp_err_t IRAM_ATTR __wrap_esp_flash_write(esp_flash_t *chip, const void *buffer, uint32_t address, uint32_t length)
{
    int64_t t0 = enter();
    atomic_fetch_add(&s_writes, 1);
    esp_err_t err = __real_esp_flash_write(chip, buffer, address, length);
    leave(t0);
    return err;
}

esp_err_t IRAM_ATTR __wrap_esp_flash_erase_region(esp_flash_t *chip, uint32_t start, uint32_t len)
{
    int64_t t0 = enter();
    atomic_fetch_add(&s_writes, 1);
    esp_err_t err = __real_esp_flash_erase_region(chip, start, len);
    leave(t0);
    return err;
}

void flash_prof_snapshot(flash_prof_snap_t *out)
{
    out->reads = atomic_load(&s_reads);
    out->writes = atomic_load(&s_writes);
    out->busy_us = atomic_load(&s_busy_us);
    out->busy = atomic_load(&s_depth) != 0;
}
