#pragma once

#include <stddef.h>
#include <stdint.h>

#include "groky_panel.h"

/* Long enough that a tap does not slide into a swipe, short enough that a
 * deliberate stroke still lands. Scales with the panel. */
#define FACE_SWIPE_PX GROKY_PX(80)

#define FACE_COLOR_COUNT 10
#define FACE_SHAPE_FULLSCREEN 25
#define FACE_SHAPE_FULLSCREEN_NAME "fullscreen"

typedef enum {
    FACE_SWIPE_NONE = 0,
    FACE_SWIPE_LEFT,
    FACE_SWIPE_RIGHT,
    FACE_SWIPE_UP,
    FACE_SWIPE_DOWN,
} face_swipe_t;

typedef enum {
    FACE_CHANGE_NONE = 0,
    FACE_CHANGE_COLOR = 1,
    FACE_CHANGE_SHAPE = 2,
    FACE_CHANGE_BOUNCE = 3,
} face_change_t;

typedef struct {
    int color;
    int shape;
    int shape_count;
    int bounced;
    int fullscreen;
} face_look_t;

/* Changing colour replaces the recolor word. It does not decode another frame. */
int face_color_change_decodes(void);

const char *face_color_name(int index);
int face_color_index(const char *name);
uint32_t face_color_rgb(int index);

/* 0 is round. The rest are the hero bodies, in page order. */
const char *face_shape_name(int index);
int face_shape_canon_count(void);
int face_shape_index(const char *name);
int face_shape_is_fullscreen(int index);
void face_look_allow_fullscreen(face_look_t *look, int on);

void face_look_init(face_look_t *look, int shape_count);
face_swipe_t face_swipe_from_delta(int dx, int dy);
/* A recognised swipe is not a tap. */
int face_swipe_is_tap(face_swipe_t swipe);
/* ok(index) is 1 when that canonical shape was baked. */
face_change_t face_look_apply(face_look_t *look, face_swipe_t swipe, int (*ok)(int index, void *ctx), void *ctx);

void face_look_store(const face_look_t *look, char *color, size_t color_n, char *shape, size_t shape_n);
void face_look_load(face_look_t *look, const char *color, const char *shape);
