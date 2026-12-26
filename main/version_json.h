#pragma once

#include <stdbool.h>
#include <stddef.h>

#define VERSION_CACHE_VERSION_MAX 32
#define VERSION_CACHE_SHA_MAX 65
#define VERSION_CACHE_TIME_MAX 48
#define VERSION_CACHE_PART_MAX 17

int version_json(char *out, size_t cap, const char *version, const char *git_sha, const char *build_time,
                 const char *partition, bool pending_verify, const char *last_rollback);

void version_cache_store(const char *version, const char *git_sha, const char *build_time, const char *partition);
bool version_cache_ready(void);
int version_cache_json(char *out, size_t cap, bool pending_verify, const char *last_rollback);
