#include "ota_view.h"

#include <stddef.h>

void ota_view_from_progress(int permille, ota_view_t *out)
{
    if (out == NULL) {
        return;
    }
    out->active = permille >= 0;
    out->hide_face = out->active;
    out->allow_ppa = !out->active;
    out->bg_rgb = out->active ? OTA_VIEW_BG_RGB : 0;
    out->ring_rgb = OTA_VIEW_RING_RGB;
    out->track_rgb = OTA_VIEW_TRACK_RGB;
    if (!out->active) {
        out->ring_permille = -1;
        return;
    }
    if (permille > 1000) {
        permille = 1000;
    }
    out->ring_permille = permille;
}

bool ota_view_ppa_allowed(int permille, bool busy)
{
    return permille < 0 && !busy;
}

bool ota_view_holds_screen(int permille, bool busy)
{
    return permille >= 0 || busy;
}

bool ota_view_freeze_redraw(bool flashing)
{
    return flashing;
}

bool ota_view_prompt_needed(bool staged, bool busy)
{
    return staged && !busy;
}

bool ota_view_install_ready(bool staged, bool busy)
{
    return staged && !busy;
}
