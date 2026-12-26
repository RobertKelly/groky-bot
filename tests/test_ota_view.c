#include "ota_view.h"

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
    ota_view_t view;

    ota_view_from_progress(-1, &view);
    expect("idle is not an OTA view", !view.active && !view.hide_face && view.allow_ppa);
    expect("idle keeps the ring hidden", view.ring_permille < 0);
    expect("idle leaves the PPA path available", ota_view_ppa_allowed(-1, false));

    ota_view_from_progress(0, &view);
    expect("progress 0 starts the OTA view", view.active && view.hide_face && !view.allow_ppa);
    expect("OTA background is dim gray", view.bg_rgb == OTA_VIEW_BG_RGB);
    expect("OTA ring is light and stays on at 0", view.ring_permille == 0 && view.ring_rgb == OTA_VIEW_RING_RGB);
    expect("OTA track is a dim gray", view.track_rgb == OTA_VIEW_TRACK_RGB);
    expect("progress 0 blocks the PPA path", !ota_view_ppa_allowed(0, true));

    ota_view_from_progress(437, &view);
    expect("mid-update keeps the same gray view", view.active && view.bg_rgb == OTA_VIEW_BG_RGB);
    expect("the ring follows progress every permille", view.ring_permille == 437);
    expect("busy without a published percent still blocks PPA", !ota_view_ppa_allowed(-1, true));
    expect("idle does not hold the OTA screen", !ota_view_holds_screen(-1, false));
    expect("progress holds the OTA screen", ota_view_holds_screen(0, true) && ota_view_holds_screen(400, false));
    expect("busy holds the OTA screen even before progress", ota_view_holds_screen(-1, true));
    expect("flash writes freeze redraws", ota_view_freeze_redraw(true) && !ota_view_freeze_redraw(false));
    expect("a staged idle image needs the install prompt", ota_view_prompt_needed(true, false));
    expect("idle or busy state does not keep the install prompt",
           !ota_view_prompt_needed(false, false) && !ota_view_prompt_needed(true, true));
    expect("install is ready only for a staged idle image",
           ota_view_install_ready(true, false) && !ota_view_install_ready(false, false) &&
               !ota_view_install_ready(true, true));

    ota_view_from_progress(1000, &view);
    expect("a finished write still holds the OTA view", view.active && view.ring_permille == 1000);
    expect("a finished write still hides the face", view.hide_face && !view.allow_ppa);

    ota_view_from_progress(1400, &view);
    expect("progress past the end clamps to a full ring", view.ring_permille == 1000);

    ota_view_from_progress(-1, NULL);
    expect("a null view is ignored", 1);

    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("ota_view tests passed\n");
    return 0;
}
