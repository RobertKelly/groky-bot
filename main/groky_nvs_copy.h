#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

/* Settings saved in NVS namespaces named <old prefix>_<suffix> ("..._wifi",
 * "..._cfg", ...) are copied once to GROKY_NVS_NS_PREFIX + the same suffix.
 * The old prefix is not named: every namespace on the partition ending in
 * "_<suffix>" other than the groky_ one is a candidate. When several match
 * one suffix, the prefix with the most matching suffixes wins; a tie copies
 * nothing for that suffix, since a later boot would tie the same way. */
#define GROKY_NVS_NS_PREFIX "groky_"

/* Written once every old namespace has been copied. */
#define GROKY_NVS_MIGRATE_NS "groky_meta"
#define GROKY_NVS_MIGRATE_KEY "legacy_nvs"

/* Most keys copied from one old namespace (the firmware uses < 20). */
#define GROKY_NVS_MIGRATE_MAX_KEYS 64
#define GROKY_NVS_MIGRATE_MAX_NS 32

/* Namespace suffixes to copy, NULL terminated. */
extern const char *const GROKY_NVS_COPY_NS[];

/* GROKY_NVS_NS_PREFIX + the suffix of an old name <prefix>_<suffix>, where
 * suffix is in GROKY_NVS_COPY_NS and prefix is not empty and not groky.
 * False when old_ns is not an old name or the result does not fit out
 * (or NVS's 15-character limit). */
bool groky_nvs_copy_name(const char *old_ns, char *out, size_t out_len);

/* Copy every key of each old namespace that its groky_ namespace does not
 * already hold, then set the GROKY_NVS_MIGRATE_NS marker so it runs once.
 * Keys already in a groky_ namespace win. Old namespaces are left in place.
 * Call after nvs_flash_init(). On an error the marker is not set and the next
 * boot tries again. */
esp_err_t groky_nvs_copy_settings(void);
