#include "face_theme.h"

uint32_t face_theme_background(bool light)
{
    return light ? FACE_BG_CREAM : FACE_BG_BLACK;
}

uint32_t face_theme_bot_rgb(bool light, int color_index, uint32_t swatch)
{
    if (light && color_index == 0) {
        return FACE_BG_BLACK;
    }
    return swatch;
}

void face_theme_load(face_paint_t *paint, bool light, int color_index, uint32_t swatch)
{
    paint->light = light;
    paint->color_index = color_index;
    paint->swatch = swatch;
    face_theme_apply(paint);
}

void face_theme_cover_black(face_paint_t *paint)
{
    paint->bg = FACE_BG_BLACK;
}

void face_theme_apply(face_paint_t *paint)
{
    paint->bg = face_theme_background(paint->light);
    paint->bot = face_theme_bot_rgb(paint->light, paint->color_index, paint->swatch);
}
