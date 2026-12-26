#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t reads;
    uint32_t writes; /* writes and erases */
    uint32_t busy_us;
    bool busy; /* a flash operation is running now */
} flash_prof_snap_t;

void flash_prof_snapshot(flash_prof_snap_t *out);
