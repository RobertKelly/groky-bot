#pragma once

#include <stdbool.h>
#include <stdint.h>

#define HANDOFF_STILL_FIRST_MS 8000
#define HANDOFF_STILL_SECOND_MS 22000
#define HANDOFF_WAIT_MS 60000

bool handoff_http_reuse(const char *open_url, const char *want_url);
int64_t handoff_elapsed_ms(int64_t start_us, int64_t now_us);
