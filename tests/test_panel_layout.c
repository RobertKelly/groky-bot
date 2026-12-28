/* Panel layout math for the selected round glass.
 * gcc -Wall -Werror -I main tests/test_panel_layout.c main/settings_model.c \
 *     main/rim_clock.c main/touch_gesture.c main/ux_status.c -lm
 * Repeat with -DGROKY_PANEL_PX=800 for the 3.4C panel. */
#include "groky_panel.h"
#include "rim_clock.h"
#include "settings_model.h"
#include "touch_gesture.h"

#include <stdio.h>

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

int main(void)
{
    expect("panel is square and even", GROKY_PANEL_PX == 720 || GROKY_PANEL_PX == 800);
    expect("centre is half the panel", GROKY_PANEL_CENTER * 2 == GROKY_PANEL_PX);
    expect("720 design pixels stay 720 on the 4C panel",
           GROKY_PANEL_PX != 720 || (GROKY_PX(704) == 704 && GROKY_PX(610) == 610 && GROKY_PX(80) == 80));
    expect("800 panel scales 720 design pixels",
           GROKY_PANEL_PX != 800 || (GROKY_PX(720) == 800 && GROKY_PX(360) == 400 && GROKY_PX(610) == 678));

    expect("settings panel matches the glass", SETTINGS_PANEL_PX == GROKY_PANEL_PX);
    expect("settings radius matches the glass", SETTINGS_RADIUS == GROKY_PANEL_CENTER);
    int y = 0, h = 0, w = 0;
    settings_content_box(&y, &h, &w);
    expect("settings content stays inside the panel", y > 0 && h > 200 && y + h < SETTINGS_PANEL_PX);
    expect("settings content corners stay inside the circle",
           settings_safe_width(y + 1, 2) >= w && settings_safe_width(y + h - 1, 2) >= w);
    int field_y = 0, field_h = 0, field_w = 0, kb_y = 0, kb_h = 0, kb_w = 0;
    settings_pass_layout(&field_y, &field_h, &field_w, &kb_y, &kb_h, &kb_w);
    expect("password keyboard stays inside the panel", kb_y > 0 && kb_y + kb_h < SETTINGS_PANEL_PX);
    expect("password keyboard corners stay inside the circle",
           settings_safe_width(kb_y + 1, 2) >= kb_w && settings_safe_width(kb_y + kb_h - 1, 2) >= kb_w);

    expect("touch rim starts on the scaled right band",
           tg_in_right_edge(TG_RIGHT_EDGE_X, GROKY_PANEL_CENTER) &&
               !tg_in_right_edge(TG_RIGHT_EDGE_X - 1, GROKY_PANEL_CENTER));
    expect("touch rim ends at the panel edge", !tg_in_right_edge(TG_SCREEN_PX, GROKY_PANEL_CENTER));
    expect("swipe travel scales with the panel", TG_SWIPE_PX == GROKY_PX(80));

    int inside = 1;
    int glass = GROKY_PANEL_CENTER - GROKY_PX(8);
    for (int i = 0; i < 12; i++) {
        int x = 0, py = 0;
        rim_clock_point(i * 300, RIM_DOT_RADIUS, &x, &py);
        long dx = x - RIM_CENTER;
        long dy = py - RIM_CENTER;
        if (dx * dx + dy * dy > (long)glass * glass || x < 0 || py < 0 || x >= GROKY_PANEL_PX ||
            py >= GROKY_PANEL_PX) {
            inside = 0;
        }
    }
    expect("rim clock dots sit inside the round glass", inside);
    expect("timer arc stays inside the panel", GROKY_PX(704) < GROKY_PANEL_PX);
    expect("ringing ring stays inside the panel", GROKY_PX(700) < GROKY_PANEL_PX);
    expect("face panel scale is 1 on 720 and 800/720 on 800",
           (GROKY_PANEL_PX == 720 && GROKY_FACE_PANEL_SCALE > 0.999f && GROKY_FACE_PANEL_SCALE < 1.001f) ||
               (GROKY_PANEL_PX == 800 && GROKY_FACE_PANEL_SCALE > 1.11f && GROKY_FACE_PANEL_SCALE < 1.12f));

    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("panel layout ok (%d px)\n", GROKY_PANEL_PX);
    return 0;
}
