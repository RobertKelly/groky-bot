#pragma once

/* Time zone setting (docs/TIMEZONE.md): the pure rules, no ESP-IDF code.
 *
 * Groky's libc (newlib) only understands POSIX TZ strings, so an IANA name
 * such as America/Chicago is looked up in main/tz_table.c (generated from
 * tzdata by tools/gen_tz_table.py). A raw POSIX TZ string is accepted too
 * when it passes tz_posix_valid(), a strict check that also refuses what
 * newlib would mis-read. tz_setting_esp.c stores the setting in NVS and
 * applies it with setenv("TZ")/tzset(). Tested on the host by
 * tests/test_tz_setting.c. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TZ_NAME_MAX 64   /* stored name incl. NUL (IANA names are at most 32) */
#define TZ_POSIX_MAX 64  /* POSIX TZ string incl. NUL */
#define TZ_ABBR_MAX 11   /* newlib keeps 3..10 characters */
#define TZ_ANSWER_MAX 200 /* get_time answer, the size of voice_client's clock[] */
#define TZ_BODY_MAX 256  /* PUT /v1/timezone body */
#define TZ_STATUS_JSON_MAX 384 /* tz_status_json output */
#define TZ_CLOCK_MIN 1700000000 /* before SNTP the clock reads 1970 */

typedef enum {
    TZ_RESOLVE_INVALID = 0, /* empty after trim is not this: see CLEAR */
    TZ_RESOLVE_ZONE,        /* a name from the table; name is its spelling there */
    TZ_RESOLVE_POSIX,       /* a raw POSIX TZ string; name is the string */
    TZ_RESOLVE_CLEAR,       /* "", "unset" or "none": back to UTC, nothing set */
} tz_resolve_t;

/* Table lookup, ASCII case-insensitive. NULL when unknown. *posix gets the
 * POSIX string (optional). */
const char *tz_table_lookup(const char *name, const char **posix);

/* Strict POSIX TZ syntax that newlib reads the same way: std name 3..10
 * letters or <3..10 of [-+0-9A-Za-z]>, offset [+-]hh[:mm[:ss]] (hh 0..24),
 * then optionally a dst name, optional offset and exactly two rules
 * ,Mm.w.d / ,Jn / ,n with an optional /hh[:mm[:ss]] (hh 0..167, no sign).
 * Nothing may follow. At most TZ_POSIX_MAX - 1 characters. */
bool tz_posix_valid(const char *s);

/* Resolve user input (surrounding spaces ignored). On ZONE / POSIX, name
 * and posix are filled; on CLEAR both are "". On INVALID nothing is
 * written beyond "" and the caller must keep the stored zone. */
tz_resolve_t tz_resolve(const char *input, char name[TZ_NAME_MAX], char posix[TZ_POSIX_MAX]);

/* The setting as stored and applied. set false means no zone: TZ unset,
 * UTC, and get_time says so. */
typedef struct {
    bool set;
    char name[TZ_NAME_MAX];   /* table spelling, or the raw POSIX string */
    char posix[TZ_POSIX_MAX]; /* what goes into TZ */
} tz_state_t;

/* A change request: *next is cur with input applied. On INVALID, *next is
 * an exact copy of cur, so a bad request never changes the stored zone. */
tz_resolve_t tz_state_update(const tz_state_t *cur, const char *input, tz_state_t *next);

/* Boot: the name read from NVS (NULL when the key is missing). Anything
 * that does not resolve any more leaves the state unset. */
void tz_state_load(const char *stored, tz_state_t *out);

/* Local time for a POSIX string, evaluated here without the libc (the same
 * rules newlib applies). utc_offset is seconds east of UTC. False when the
 * string is not valid. */
typedef struct {
    struct tm tm;      /* tm_year.. tm_isdst filled, local */
    long utc_offset;   /* seconds east of UTC, e.g. -21600 for CST */
    char abbr[TZ_ABBR_MAX];
} tz_local_t;
bool tz_posix_local(const char *posix, int64_t utc, tz_local_t *out);

/* Seconds east of UTC from a local broken-down time and the UTC instant. */
long tz_tm_offset(const struct tm *local, int64_t utc);

/* The get_time answer.
 * set:   "Local time is 8:36 AM CST on Sunday, December 20, 2026
 *         (America/Chicago). Say it in a few words."
 *         A numeric abbreviation such as "-03" is spoken as UTC-3.
 * unset: says it is UTC and that no time zone is set.
 * False (out "") when the clock is not set yet (utc < TZ_CLOCK_MIN), on a
 * NULL tm, or when out is too small. */
bool tz_time_answer(int64_t utc, const struct tm *local, const char *abbr, long utc_offset, bool set,
                    const char *name, char *out, size_t cap);

/* "2026-12-20 08:36 CST" (or "UTC-03:00" for a numeric abbreviation). */
int tz_local_string(const struct tm *local, const char *abbr, long utc_offset, char *out, size_t cap);

/* "-06:00" */
int tz_offset_string(long utc_offset, char *out, size_t cap);

/* PUT /v1/timezone body: a JSON object with "timezone": string or null
 * (null clears). Other members are ignored. Returns NULL on success with
 * value filled ("" for null), else the error code for {"error":...}:
 * "json" (not one JSON object), "timezone" (missing or not a string or
 * null, or too long). */
const char *tz_body_value(const char *body, size_t len, char *value, size_t cap);

/* {"timezone":"America/Chicago","set":true,"posix":"CST6CDT,...",
 *  "clock_set":true,"local_time":"2026-12-20 08:36 CST","utc_offset":"-06:00",
 *  "tzdata":"2026f"}. timezone is null when unset; local_time and
 * utc_offset are null when the clock is not set. Returns the length or -1. */
int tz_status_json(const char *name, const char *posix, bool set, int64_t utc, const struct tm *local,
                   const char *abbr, long utc_offset, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
