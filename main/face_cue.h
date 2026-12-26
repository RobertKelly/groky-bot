#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;
    const char *color;
    const char *shape;
} face_cue_t;

const face_cue_t *face_cue_find(const char *name);
int face_cue_count(void);
const face_cue_t *face_cue_at(int index);
int face_cue_look_json(const char *name, char *out, size_t cap);
bool face_cue_show_type(const char *type);

#ifdef __cplusplus
}
#endif
