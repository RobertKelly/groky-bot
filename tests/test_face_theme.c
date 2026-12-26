#include "face_theme.h"

#include <stdio.h>
#include <stdlib.h>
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

/* Boot with the light theme and the white swatch saved. The player paints
 * cream, face_ui_init covers that with black, and the theme must be
 * applied again or the bot stays black on black. */
static void test_light_boot_is_cream(void)
{
    face_paint_t paint;
    face_theme_load(&paint, true, 0, 0xFFFFFFu);
    expect("saved light theme is cream", paint.bg == FACE_BG_CREAM);
    expect("white swatch is a black bot", paint.bot == FACE_BG_BLACK);
    face_theme_cover_black(&paint);
    expect("face_ui_init covers the screen black", paint.bg == FACE_BG_BLACK);
    face_theme_apply(&paint);
    expect("boot background is cream", paint.bg == FACE_BG_CREAM);
    expect("bot stays black on cream", paint.bot == FACE_BG_BLACK);
}

static void test_dark_boot_stays_black(void)
{
    face_paint_t paint;
    face_theme_load(&paint, false, 0, 0xFFFFFFu);
    face_theme_cover_black(&paint);
    face_theme_apply(&paint);
    expect("dark boot background is black", paint.bg == FACE_BG_BLACK);
    expect("white bot on black", paint.bot == 0xFFFFFFu);
}

static void test_light_blue_stays_blue(void)
{
    face_paint_t paint;
    face_theme_load(&paint, true, 7, 0x3C82F6u);
    face_theme_cover_black(&paint);
    face_theme_apply(&paint);
    expect("blue on cream stays blue", paint.bot == 0x3C82F6u);
    expect("blue boot background is cream", paint.bg == FACE_BG_CREAM);
}

int main(void)
{
    test_light_boot_is_cream();
    test_dark_boot_stays_black();
    test_light_blue_stays_blue();
    if (g_failed != 0) {
        fprintf(stderr, "%d face theme checks failed\n", g_failed);
        return 1;
    }
    printf("face theme checks passed\n");
    return 0;
}
