#include "settings_model.h"

#include <math.h>
#include <stdio.h>

static const char *k_titles[SETTINGS_PAGE_COUNT] = {
    "Settings", "Controls", "Display", "Audio & Voice", "Network", "Status", "System",
};

const char *settings_page_title(settings_page_t page)
{
    if (!settings_page_valid((int)page)) {
        return k_titles[0];
    }
    return k_titles[page];
}

bool settings_page_valid(int page)
{
    return page >= 0 && page < SETTINGS_PAGE_COUNT;
}

settings_page_t settings_page_next(settings_page_t page)
{
    if (!settings_page_valid((int)page) || page == SETTINGS_HOME) {
        return SETTINGS_HOME;
    }
    return page == SETTINGS_SYSTEM ? SETTINGS_CONTROLS : (settings_page_t)(page + 1);
}

settings_page_t settings_page_prev(settings_page_t page)
{
    if (!settings_page_valid((int)page) || page == SETTINGS_HOME) {
        return SETTINGS_HOME;
    }
    return page == SETTINGS_CONTROLS ? SETTINGS_SYSTEM : (settings_page_t)(page - 1);
}

int settings_safe_width(int y_center, int h)
{
    int r = SETTINGS_RADIUS - SETTINGS_BEZEL_MARGIN;
    int top = y_center - h / 2 - SETTINGS_RADIUS;
    int bottom = y_center + h - h / 2 - SETTINGS_RADIUS;
    int far = top < 0 ? -top : top;
    int far_b = bottom < 0 ? -bottom : bottom;
    if (far_b > far) {
        far = far_b;
    }
    if (far >= r) {
        return 0;
    }
    double half = sqrt((double)r * r - (double)far * far);
    return (int)(2.0 * half);
}

void settings_content_box(int *y, int *h, int *w)
{
    /* Header row and footer row of target height sit at the top and
     * bottom of a square inscribed in the safe circle. */
    int r = SETTINGS_RADIUS - SETTINGS_BEZEL_MARGIN;
    int half = (int)((double)r / 1.41421356);
    int top = SETTINGS_RADIUS - half;
    int content_top = top + SETTINGS_TARGET_PX + SETTINGS_ROW_GAP;
    int content_bottom = SETTINGS_RADIUS + half - SETTINGS_TARGET_PX - SETTINGS_ROW_GAP;
    *y = content_top;
    *h = content_bottom - content_top;
    *w = 2 * half;
}

bool settings_scan_retry(bool failed, int attempts, int64_t since_ms)
{
    return failed && attempts < SETTINGS_SCAN_RETRIES && since_ms >= SETTINGS_SCAN_RETRY_MS;
}

void settings_pass_layout(int *field_y, int *field_h, int *field_w, int *kb_y, int *kb_h, int *kb_w)
{
    int y = 0;
    int h = 0;
    int w = 0;
    settings_content_box(&y, &h, &w);
    int foot = y + h + SETTINGS_ROW_GAP;
    *field_y = y;
    *field_h = SETTINGS_MIN_TARGET_PX;
    *field_w = w;
    *kb_y = *field_y + *field_h + SETTINGS_ROW_GAP;
    *kb_h = foot - SETTINGS_ROW_GAP - *kb_y;
    *kb_w = settings_safe_width(*kb_y + *kb_h / 2, *kb_h);
    if (*kb_w > w) {
        *kb_w = w;
    }
}

void settings_format_uptime(int64_t seconds, char *out, size_t out_len)
{
    if (seconds < 0) {
        seconds = 0;
    }
    long long d = seconds / 86400;
    long long h = (seconds / 3600) % 24;
    long long m = (seconds / 60) % 60;
    long long s = seconds % 60;
    if (d > 0) {
        snprintf(out, out_len, "%lldd %02lldh %02lldm", d, h, m);
    } else if (h > 0) {
        snprintf(out, out_len, "%lldh %02lldm", h, m);
    } else {
        snprintf(out, out_len, "%lldm %llds", m, s);
    }
}

void settings_format_bytes(uint32_t bytes, char *out, size_t out_len)
{
    if (bytes >= 1024u * 1024u) {
        unsigned tenths = (unsigned)(((unsigned long long)bytes * 10u) / (1024u * 1024u));
        snprintf(out, out_len, "%u.%u MB", tenths / 10, tenths % 10);
    } else {
        snprintf(out, out_len, "%u KB", (unsigned)(bytes / 1024u));
    }
}

int settings_brightness_snap(int pct)
{
    int snapped = ((pct + 2) / 5) * 5;
    if (snapped < 10) {
        snapped = 10;
    }
    if (snapped > 100) {
        snapped = 100;
    }
    return snapped;
}

int settings_hour_step(int hour, int delta)
{
    return (((hour + delta) % 24) + 24) % 24;
}
