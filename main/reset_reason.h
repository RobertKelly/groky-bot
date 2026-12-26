#pragma once

#include <stdint.h>

void reset_reason_boot(void);
int reset_reason_last(void);
uint32_t reset_reason_boot_count(void);
uint32_t reset_reason_uptime_s(void);
