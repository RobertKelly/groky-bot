/* Round settings menu rules and status store.
 * gcc -Wall -Werror -I main tests/test_settings_model.c main/settings_model.c main/ux_status.c -lm */
#include "settings_model.h"
#include "ux_status.h"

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

static void test_pages(void)
{
    expect("six categories plus home", SETTINGS_PAGE_COUNT == 7);
    expect("titles", strcmp(settings_page_title(SETTINGS_CONTROLS), "Controls") == 0 &&
                         strcmp(settings_page_title(SETTINGS_DISPLAY), "Display") == 0 &&
                         strcmp(settings_page_title(SETTINGS_AUDIO), "Audio & Voice") == 0 &&
                         strcmp(settings_page_title(SETTINGS_NETWORK), "Network") == 0 &&
                         strcmp(settings_page_title(SETTINGS_STATUS), "Status") == 0 &&
                         strcmp(settings_page_title(SETTINGS_SYSTEM), "System") == 0);
    expect("bad page title falls back", strcmp(settings_page_title((settings_page_t)99), "Settings") == 0);
    settings_page_t p = SETTINGS_CONTROLS;
    int visited = 0;
    for (int i = 0; i < 6; i++) {
        visited |= 1 << p;
        p = settings_page_next(p);
    }
    expect("Next visits every category and wraps", p == SETTINGS_CONTROLS && visited == 0x7E);
    expect("Back from Controls wraps to System", settings_page_prev(SETTINGS_CONTROLS) == SETTINGS_SYSTEM);
    expect("Back then Next returns", settings_page_next(settings_page_prev(SETTINGS_STATUS)) == SETTINGS_STATUS);
    expect("Home stays Home", settings_page_next(SETTINGS_HOME) == SETTINGS_HOME &&
                                  settings_page_prev(SETTINGS_HOME) == SETTINGS_HOME);
    expect("invalid page goes Home", settings_page_next((settings_page_t)42) == SETTINGS_HOME);
}

static void test_layout(void)
{
    expect("targets are thumb sized", SETTINGS_TARGET_PX >= SETTINGS_MIN_TARGET_PX && SETTINGS_MIN_TARGET_PX >= 64);
    int mid = settings_safe_width(SETTINGS_RADIUS, SETTINGS_TARGET_PX);
    expect("a row through the centre is wide",
           mid > SETTINGS_PANEL_PX * 5 / 6 && mid < 2 * (SETTINGS_RADIUS - SETTINGS_BEZEL_MARGIN) + 1);
    int high = settings_safe_width(SETTINGS_RADIUS / 3, SETTINGS_TARGET_PX);
    expect("rows near the top are narrower", high > 0 && high < mid);
    expect("a row at the very top does not fit", settings_safe_width(SETTINGS_RADIUS / 18, SETTINGS_TARGET_PX) == 0);
    expect("symmetric top and bottom",
           settings_safe_width(SETTINGS_RADIUS - 210, SETTINGS_TARGET_PX) ==
               settings_safe_width(SETTINGS_RADIUS + 210, SETTINGS_TARGET_PX));
    int y = 0, h = 0, w = 0;
    settings_content_box(&y, &h, &w);
    expect("content box is inside the panel", y > 0 && h > 200 && y + h < SETTINGS_PANEL_PX);
    /* Every corner of the content box (and header/footer rows) is inside the safe circle. */
    int cx = SETTINGS_RADIUS - w / 2;
    int ok = settings_safe_width(y + 1, 2) >= w && settings_safe_width(y + h - 1, 2) >= w;
    expect("content corners do not clip at the bezel", ok && cx > 0);
    int header_y = y - SETTINGS_ROW_GAP - SETTINGS_TARGET_PX / 2;
    expect("header row fits the circle", settings_safe_width(header_y, SETTINGS_TARGET_PX) >= w - 2);
    int footer_y = y + h + SETTINGS_ROW_GAP + SETTINGS_TARGET_PX / 2;
    expect("footer row fits the circle", settings_safe_width(footer_y, SETTINGS_TARGET_PX) >= w - 2);
}

static void test_misc(void)
{
    expect("scan retries after a failure", settings_scan_retry(true, 0, 800));
    expect("no retry too soon", !settings_scan_retry(true, 0, 400));
    expect("no retry after 5 tries", !settings_scan_retry(true, 5, 5000));
    expect("no retry on success", !settings_scan_retry(false, 0, 5000));
    {
        int field_y = 0, field_h = 0, field_w = 0, kb_y = 0, kb_h = 0, kb_w = 0;
        settings_pass_layout(&field_y, &field_h, &field_w, &kb_y, &kb_h, &kb_w);
        expect("password field is thumb sized", field_h >= SETTINGS_MIN_TARGET_PX && field_w > 300);
        expect("keyboard sits below the field", kb_y >= field_y + field_h);
        expect("keyboard is tall enough for keys", kb_h >= 200 && kb_w >= 280);
        expect("keyboard stays inside the panel", kb_y > 0 && kb_y + kb_h < SETTINGS_PANEL_PX);
        int kb_top = settings_safe_width(kb_y + 1, 2);
        int kb_bot = settings_safe_width(kb_y + kb_h - 1, 2);
        expect("keyboard corners stay inside the circle", kb_top >= kb_w && kb_bot >= kb_w);
    }

    char buf[32];
    settings_format_uptime(3 * 86400 + 4 * 3600 + 12 * 60 + 9, buf, sizeof(buf));
    expect("uptime days", strcmp(buf, "3d 04h 12m") == 0);
    settings_format_uptime(4 * 3600 + 12 * 60, buf, sizeof(buf));
    expect("uptime hours", strcmp(buf, "4h 12m") == 0);
    settings_format_uptime(12 * 60 + 5, buf, sizeof(buf));
    expect("uptime minutes", strcmp(buf, "12m 5s") == 0);
    settings_format_uptime(-4, buf, sizeof(buf));
    expect("negative uptime is 0", strcmp(buf, "0m 0s") == 0);
    settings_format_bytes(12900000u, buf, sizeof(buf));
    expect("MB", strcmp(buf, "12.3 MB") == 0);
    settings_format_bytes(524288u, buf, sizeof(buf));
    expect("KB", strcmp(buf, "512 KB") == 0);

    expect("brightness snaps to 5", settings_brightness_snap(43) == 45 && settings_brightness_snap(42) == 40);
    expect("brightness floor 10", settings_brightness_snap(0) == 10);
    expect("brightness ceiling 100", settings_brightness_snap(140) == 100);
    expect("hours wrap up", settings_hour_step(23, 1) == 0);
    expect("hours wrap down", settings_hour_step(0, -1) == 23);
}

static void test_status(void)
{
    int64_t at = -1;
    expect("no session yet", ux_status_last_turn(&at) == UX_TURN_NONE &&
                                 strcmp(ux_status_turn_name(UX_TURN_NONE), "no session yet") == 0);
    ux_status_note_turn(UX_TURN_REPLY, 65000);
    expect("last reply recorded", ux_status_last_turn(&at) == UX_TURN_REPLY && at == 65000);
    ux_status_note_turn(UX_TURN_ERROR, 70500);
    expect("latest result wins", ux_status_last_turn(&at) == UX_TURN_ERROR && at == 70000);
    expect("names", strcmp(ux_status_turn_name(UX_TURN_MISS), "didn't catch that") == 0 &&
                        strcmp(ux_status_turn_name(UX_TURN_CANCEL), "stopped") == 0);
}

int main(void)
{
    test_pages();
    test_layout();
    test_misc();
    test_status();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("settings model ok\n");
    return 0;
}
