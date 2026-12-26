#include "face_gesture.h"

#include <string.h>

typedef struct {
    const char *name;
    uint32_t rgb;
} face_swatch_t;

/* Page order. White is last so a right swipe from magenta wraps to brown,
 * and the saved default name is still white. */
static const face_swatch_t k_colors[FACE_COLOR_COUNT] = {
    {"brown", 0x97683D}, {"red", 0xEA4045},    {"orange", 0xED712E}, {"yellow", 0xF19D38},
    {"green", 0x5BC67A}, {"cyan", 0x54B9A6},   {"blue", 0x3C82F6},   {"violet", 0x885CF5},
    {"magenta", 0xEB4699}, {"white", 0xFFFFFF},
};

static const char *k_shapes[] = {
    /* The first 8 keep their indices; the rest follow the site picker. */
    "round", "squircle", "teardrop", "dome", "tablet", "clover", "cylinder", "pebble",
    "bean", "egg", "capsule", "hex", "gem", "crystal", "wedge", "shield", "arch",
    "cloud", "leaf", "square", "sparkle", "flower", "heart", "house", "star",
};

int face_color_change_decodes(void)
{
    return 0;
}

const char *face_color_name(int index)
{
    if (index < 0 || index >= FACE_COLOR_COUNT) {
        return k_colors[FACE_COLOR_COUNT - 1].name;
    }
    return k_colors[index].name;
}

int face_color_index(const char *name)
{
    int i;
    if (name == NULL) {
        return -1;
    }
    for (i = 0; i < FACE_COLOR_COUNT; i++) {
        if (strcmp(k_colors[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

uint32_t face_color_rgb(int index)
{
    if (index < 0 || index >= FACE_COLOR_COUNT) {
        return k_colors[FACE_COLOR_COUNT - 1].rgb;
    }
    return k_colors[index].rgb;
}

int face_shape_canon_count(void)
{
    return (int)(sizeof(k_shapes) / sizeof(k_shapes[0]));
}

const char *face_shape_name(int index)
{
    if (index == FACE_SHAPE_FULLSCREEN) {
        return FACE_SHAPE_FULLSCREEN_NAME;
    }
    if (index < 0 || index >= face_shape_canon_count()) {
        return k_shapes[0];
    }
    return k_shapes[index];
}

int face_shape_index(const char *name)
{
    int i;
    if (name == NULL) {
        return -1;
    }
    for (i = 0; i < face_shape_canon_count(); i++) {
        if (strcmp(k_shapes[i], name) == 0) {
            return i;
        }
    }
    if (strcmp(name, FACE_SHAPE_FULLSCREEN_NAME) == 0 || strcmp(name, "full") == 0) {
        return FACE_SHAPE_FULLSCREEN;
    }
    return -1;
}

int face_shape_is_fullscreen(int index)
{
    return index == FACE_SHAPE_FULLSCREEN;
}

void face_look_allow_fullscreen(face_look_t *look, int on)
{
    look->fullscreen = on ? 1 : 0;
}

void face_look_init(face_look_t *look, int shape_count)
{
    int white = face_color_index("white");
    look->color = white >= 0 ? white : 0;
    look->shape = 0;
    look->shape_count = shape_count > 0 ? shape_count : 1;
    look->bounced = 0;
    look->fullscreen = 0;
}

face_swipe_t face_swipe_from_delta(int dx, int dy)
{
    int adx = dx < 0 ? -dx : dx;
    int ady = dy < 0 ? -dy : dy;
    if (adx < FACE_SWIPE_PX && ady < FACE_SWIPE_PX) {
        return FACE_SWIPE_NONE;
    }
    if (adx >= ady) {
        return dx > 0 ? FACE_SWIPE_RIGHT : FACE_SWIPE_LEFT;
    }
    return dy > 0 ? FACE_SWIPE_DOWN : FACE_SWIPE_UP;
}

int face_swipe_is_tap(face_swipe_t swipe)
{
    return swipe == FACE_SWIPE_NONE;
}

static int shape_ok(int index, int (*ok)(int, void *), void *ctx)
{
    if (ok == NULL) {
        return 1;
    }
    return ok(index, ctx);
}

static int step_shape(face_look_t *look, int dir, int (*ok)(int, void *), void *ctx)
{
    int canon = face_shape_canon_count();
    int n = canon;
    int i;
    int start = look->shape;
    if (canon <= 1 || look->shape_count <= 1) {
        look->bounced++;
        return FACE_CHANGE_BOUNCE;
    }
    if (look->fullscreen || start == FACE_SHAPE_FULLSCREEN) {
        n = canon + 1;
    }
    for (i = 1; i < n; i++) {
        int next = (start + dir * i) % n;
        if (next < 0) {
            next += n;
        }
        if (next == FACE_SHAPE_FULLSCREEN) {
            if (look->fullscreen && next != start) {
                look->shape = next;
                return FACE_CHANGE_SHAPE;
            }
            continue;
        }
        if (next != start && shape_ok(next, ok, ctx)) {
            look->shape = next;
            return FACE_CHANGE_SHAPE;
        }
    }
    look->bounced++;
    return FACE_CHANGE_BOUNCE;
}

face_change_t face_look_apply(face_look_t *look, face_swipe_t swipe, int (*ok)(int index, void *ctx), void *ctx)
{
    if (swipe == FACE_SWIPE_RIGHT) {
        look->color = (look->color + 1) % FACE_COLOR_COUNT;
        return FACE_CHANGE_COLOR;
    }
    if (swipe == FACE_SWIPE_LEFT) {
        look->color = (look->color + FACE_COLOR_COUNT - 1) % FACE_COLOR_COUNT;
        return FACE_CHANGE_COLOR;
    }
    if (swipe == FACE_SWIPE_DOWN) {
        return (face_change_t)step_shape(look, 1, ok, ctx);
    }
    if (swipe == FACE_SWIPE_UP) {
        return (face_change_t)step_shape(look, -1, ok, ctx);
    }
    return FACE_CHANGE_NONE;
}

void face_look_store(const face_look_t *look, char *color, size_t color_n, char *shape, size_t shape_n)
{
    const char *c = face_color_name(look->color);
    const char *s = face_shape_name(look->shape);
    if (color != NULL && color_n > 0) {
        strncpy(color, c, color_n - 1);
        color[color_n - 1] = '\0';
    }
    if (shape != NULL && shape_n > 0) {
        strncpy(shape, s, shape_n - 1);
        shape[shape_n - 1] = '\0';
    }
}

void face_look_load(face_look_t *look, const char *color, const char *shape)
{
    int c = face_color_index(color);
    int s = face_shape_index(shape);
    if (c >= 0) {
        look->color = c;
    }
    if (s >= 0) {
        look->shape = s;
    }
}
