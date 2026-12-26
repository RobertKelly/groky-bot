#include "voice_prefs.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static const char *const k_voices[VOICE_PREFS_COUNT] = {
    "ara",    "eve",    "leo",    "rex",    "sal",    "carina", "zagan",
    "helix",  "orion",  "luna",   "iris",   "altair", "zenith", "perseus",
    "helios", "lux",    "kepler", "rigel",  "cosmo",  "celeste", "ursa",
    "sirius", "lumen",  "castor", "naksh",  "atlas",  "aurora", "liora",
};

int voice_prefs_count(void)
{
    return VOICE_PREFS_COUNT;
}

const char *voice_prefs_name(int index)
{
    if (index < 0 || index >= VOICE_PREFS_COUNT) {
        return NULL;
    }
    return k_voices[index];
}

int voice_prefs_find(const char *name)
{
    if (name == NULL) {
        return -1;
    }
    while (*name != '\0' && isspace((unsigned char)*name)) {
        name++;
    }
    size_t len = strlen(name);
    while (len > 0 && isspace((unsigned char)name[len - 1])) {
        len--;
    }
    if (len == 0 || len >= VOICE_PREFS_NAME_MAX) {
        return -1;
    }
    for (int i = 0; i < VOICE_PREFS_COUNT; i++) {
        const char *cand = k_voices[i];
        if (strlen(cand) != len) {
            continue;
        }
        size_t j = 0;
        while (j < len && tolower((unsigned char)name[j]) == (unsigned char)cand[j]) {
            j++;
        }
        if (j == len) {
            return i;
        }
    }
    return -1;
}

const char *voice_prefs_canonical(const char *name)
{
    int idx = voice_prefs_find(name);
    return idx >= 0 ? k_voices[idx] : NULL;
}

const char *voice_prefs_next(const char *current)
{
    int idx = voice_prefs_find(current);
    if (idx < 0) {
        return k_voices[0];
    }
    return k_voices[(idx + 1) % VOICE_PREFS_COUNT];
}

void voice_prefs_display(const char *name, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    const char *canon = voice_prefs_canonical(name);
    if (canon == NULL) {
        canon = VOICE_PREFS_DEFAULT;
    }
    int n = snprintf(out, cap, "%s", canon);
    if (n > 0 && out[0] != '\0') {
        out[0] = (char)toupper((unsigned char)out[0]);
    }
}

size_t voice_prefs_format_list(char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return 0;
    }
    size_t used = 0;
    out[0] = '\0';
    for (int i = 0; i < VOICE_PREFS_COUNT; i++) {
        int n = snprintf(out + used, cap - used, "%s%s", i > 0 ? ", " : "", k_voices[i]);
        if (n < 0 || (size_t)n >= cap - used) {
            return used;
        }
        used += (size_t)n;
    }
    return used;
}

size_t voice_prefs_format_session_update(const char *voice, char *out, size_t cap)
{
    const char *canon = voice_prefs_canonical(voice);
    if (canon == NULL || out == NULL || cap == 0) {
        return 0;
    }
    int n = snprintf(out, cap, "{\"type\":\"session.update\",\"session\":{\"voice\":\"%s\"}}", canon);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return 0;
    }
    return (size_t)n;
}

size_t voice_prefs_format_list_json(const char *current, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return 0;
    }
    const char *canon = voice_prefs_canonical(current);
    if (canon == NULL) {
        canon = VOICE_PREFS_DEFAULT;
    }
    int head = snprintf(out, cap, "{\"current\":\"%s\",\"voices\":[", canon);
    if (head < 0 || (size_t)head >= cap) {
        out[0] = '\0';
        return 0;
    }
    size_t used = (size_t)head;
    for (int i = 0; i < VOICE_PREFS_COUNT; i++) {
        int n = snprintf(out + used, cap - used, "%s\"%s\"", i > 0 ? "," : "", k_voices[i]);
        if (n < 0 || (size_t)n >= cap - used) {
            out[0] = '\0';
            return 0;
        }
        used += (size_t)n;
    }
    int tail = snprintf(out + used, cap - used, "]}");
    if (tail < 0 || (size_t)tail >= cap - used) {
        out[0] = '\0';
        return 0;
    }
    return used + (size_t)tail;
}
