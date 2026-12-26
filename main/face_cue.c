#include "face_cue.h"

#include <stdio.h>
#include <string.h>

static const face_cue_t k_cues[] = {
    {"working", "#3DDCFF", NULL},
    {"progress", "#3DDCFF", NULL},
    {"done", "#3DDC84", "sparkle"},
    {"success", "#3DDC84", "sparkle"},
    {"happy", "#EB4699", "heart"},
    {"attention", "#FFB020", "star"},
    {"reminder", "#FFB020", "star"},
    {"question", "#9B7BFF", "cloud"},
    {"warning", "#FF6B6B", "shield"},
    {"error", "#FF6B6B", NULL},
    {"calm", "#7AA2FF", "pebble"},
};

#define CUE_COUNT ((int)(sizeof(k_cues) / sizeof(k_cues[0])))

const face_cue_t *face_cue_find(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return NULL;
    }
    for (int i = 0; i < CUE_COUNT; i++) {
        if (strcmp(k_cues[i].name, name) == 0) {
            return &k_cues[i];
        }
    }
    return NULL;
}

int face_cue_count(void)
{
    return CUE_COUNT;
}

const face_cue_t *face_cue_at(int index)
{
    return index >= 0 && index < CUE_COUNT ? &k_cues[index] : NULL;
}

int face_cue_look_json(const char *name, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    const face_cue_t *cue = face_cue_find(name);
    if (cue == NULL) {
        return -1;
    }
    int n = cue->shape != NULL ? snprintf(out, cap, "{\"color\":\"%s\",\"shape\":\"%s\"}", cue->color, cue->shape)
                               : snprintf(out, cap, "{\"color\":\"%s\"}", cue->color);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

bool face_cue_show_type(const char *type)
{
    return type != NULL && strcmp(type, "cue") == 0;
}
