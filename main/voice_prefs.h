#pragma once

#include <stddef.h>

/* Built-in xAI Realtime voices (28 total, canonical lowercase). */
#define VOICE_PREFS_COUNT 28
#define VOICE_PREFS_NAME_MAX 16
#define VOICE_PREFS_DEFAULT "eve"

int voice_prefs_count(void);
/* Canonical lowercase voice name at [0, VOICE_PREFS_COUNT), or NULL. */
const char *voice_prefs_name(int index);
/* Case-insensitive lookup (ignoring surrounding ASCII whitespace), or -1. */
int voice_prefs_find(const char *name);
/* Canonical lowercase voice name for name (case-insensitive), or NULL. */
const char *voice_prefs_canonical(const char *name);
/* Next voice in the list after current (wraps around). Unknown/NULL -> index 0. */
const char *voice_prefs_next(const char *current);
/* Capitalized display label (e.g. "eve" -> "Eve"). Falls back to "Eve". */
void voice_prefs_display(const char *name, char *out, size_t cap);
/* Comma-separated list of all 28 voices. Returns length written (excluding NUL). */
size_t voice_prefs_format_list(char *out, size_t cap);
/* Format {"type":"session.update","session":{"voice":"<canonical>"}}.
 * Returns length written, or 0 if voice is invalid or cap is too small. */
size_t voice_prefs_format_session_update(const char *voice, char *out, size_t cap);
/* Format {"current":"<canonical>","voices":["ara","eve",...]}.
 * Returns length written, or 0 if cap is too small. */
size_t voice_prefs_format_list_json(const char *current, char *out, size_t cap);
