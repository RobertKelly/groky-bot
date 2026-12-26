#include "face_gesture.h"

#include <stdio.h>
#include <string.h>

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

/* The 8 original shapes keep indices 0..7; the 17 site shapes follow in
 * the grok.com/product/bot picker's order. */
static const char *const k_all[] = {
    "round", "squircle", "teardrop", "dome", "tablet", "clover", "cylinder", "pebble",
    "bean", "egg", "capsule", "hex", "gem", "crystal", "wedge", "shield", "arch",
    "cloud", "leaf", "square", "sparkle", "flower", "heart", "house", "star",
};
#define ALL_COUNT ((int)(sizeof(k_all) / sizeof(k_all[0])))

static int all_shapes(int index, void *ctx)
{
    (void)index;
    (void)ctx;
    return 1;
}

static int only_round(int index, void *ctx)
{
    (void)ctx;
    return index == 0;
}

int main(void)
{
    face_look_t look;
    char color[16];
    char shape[16];
    int white;
    int i;

    expect("ten colours", FACE_COLOR_COUNT == 10);
    expect("swipe threshold suits a 720 panel", FACE_SWIPE_PX >= 64 && FACE_SWIPE_PX <= 120);
    expect("a colour change decodes no extra frame", face_color_change_decodes() == 0);
    expect("right from a short move is still a tap",
           face_swipe_is_tap(face_swipe_from_delta(FACE_SWIPE_PX - 1, 0)));
    expect("80 px right is a swipe", face_swipe_from_delta(FACE_SWIPE_PX, 10) == FACE_SWIPE_RIGHT);
    expect("80 px left is a swipe", face_swipe_from_delta(-FACE_SWIPE_PX, 0) == FACE_SWIPE_LEFT);
    expect("80 px down is a swipe", face_swipe_from_delta(10, FACE_SWIPE_PX) == FACE_SWIPE_DOWN);
    expect("80 px up is a swipe", face_swipe_from_delta(0, -90) == FACE_SWIPE_UP);
    expect("a swipe is not a tap", !face_swipe_is_tap(FACE_SWIPE_LEFT));

    white = face_color_index("white");
    face_look_init(&look, face_shape_canon_count());
    expect("default colour is white", look.color == white);
    expect("right wraps white to brown",
           face_look_apply(&look, FACE_SWIPE_RIGHT, all_shapes, NULL) == FACE_CHANGE_COLOR &&
               strcmp(face_color_name(look.color), "brown") == 0);
    for (i = 0; i < 9; i++) {
        face_look_apply(&look, FACE_SWIPE_RIGHT, all_shapes, NULL);
    }
    expect("nine rights from brown lands on white", strcmp(face_color_name(look.color), "white") == 0);
    face_look_apply(&look, FACE_SWIPE_LEFT, all_shapes, NULL);
    expect("left from white is magenta", strcmp(face_color_name(look.color), "magenta") == 0);

    face_look_init(&look, face_shape_canon_count());
    expect("down leaves round",
           face_look_apply(&look, FACE_SWIPE_DOWN, all_shapes, NULL) == FACE_CHANGE_SHAPE &&
               strcmp(face_shape_name(look.shape), "squircle") == 0);
    expect("up returns to round",
           face_look_apply(&look, FACE_SWIPE_UP, all_shapes, NULL) == FACE_CHANGE_SHAPE && look.shape == 0);
    {
        int s;
        int names = face_shape_canon_count() == ALL_COUNT && ALL_COUNT == 25;
        int down = 1;
        int up = 1;
        for (s = 0; s < ALL_COUNT && names; s++) {
            if (strcmp(face_shape_name(s), k_all[s]) != 0 || face_shape_index(k_all[s]) != s) {
                names = 0;
            }
        }
        expect("25 canonical shapes: round .. pebble, then bean .. star", names);
        face_look_init(&look, face_shape_canon_count());
        for (s = 1; s <= ALL_COUNT; s++) {
            face_change_t change = face_look_apply(&look, FACE_SWIPE_DOWN, all_shapes, NULL);
            if (change != FACE_CHANGE_SHAPE || strcmp(face_shape_name(look.shape), k_all[s % ALL_COUNT]) != 0) {
                down = 0;
                break;
            }
        }
        expect("down visits all 25 bodies in order then wraps to round", down && look.shape == 0);
        for (s = ALL_COUNT - 1; s >= 0; s--) {
            face_change_t change = face_look_apply(&look, FACE_SWIPE_UP, all_shapes, NULL);
            if (change != FACE_CHANGE_SHAPE || strcmp(face_shape_name(look.shape), k_all[s]) != 0) {
                up = 0;
                break;
            }
        }
        expect("up from round wraps to star and visits all 25 back to round", up && look.shape == 0);
    }
    face_look_init(&look, 1);
    expect("one shape bounces",
           face_look_apply(&look, FACE_SWIPE_UP, only_round, NULL) == FACE_CHANGE_BOUNCE && look.shape == 0 &&
               look.bounced == 1);

    face_look_init(&look, face_shape_canon_count());
    face_look_apply(&look, FACE_SWIPE_RIGHT, all_shapes, NULL);
    face_look_apply(&look, FACE_SWIPE_DOWN, all_shapes, NULL);
    face_look_store(&look, color, sizeof(color), shape, sizeof(shape));
    face_look_init(&look, face_shape_canon_count());
    face_look_load(&look, color, shape);
    expect("nvs round trip keeps colour and shape",
           strcmp(face_color_name(look.color), "brown") == 0 && strcmp(face_shape_name(look.shape), "squircle") == 0);
    face_look_load(&look, "nope", "cube");
    expect("unknown nvs values stay put",
           strcmp(face_color_name(look.color), "brown") == 0 && look.shape == face_shape_index("squircle"));
    face_look_init(&look, face_shape_canon_count());
    face_look_apply(&look, FACE_SWIPE_UP, all_shapes, NULL);
    face_look_store(&look, color, sizeof(color), shape, sizeof(shape));
    face_look_init(&look, face_shape_canon_count());
    face_look_load(&look, color, shape);
    expect("nvs round trip keeps a new site shape (star)", strcmp(face_shape_name(look.shape), "star") == 0);

    if (g_failed) {
        fprintf(stderr, "%d gesture checks failed\n", g_failed);
        return 1;
    }
    printf("gesture checks passed\n");
    return 0;
}
