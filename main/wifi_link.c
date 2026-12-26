#include "wifi_link.h"

#include <stdio.h>
#include <string.h>

static void copy_text(char *dst, size_t dst_len, const char *src)
{
    size_t n = 0;
    if (dst == NULL || dst_len == 0) {
        return;
    }
    if (src != NULL) {
        while (src[n] != '\0' && n + 1 < dst_len) {
            dst[n] = src[n];
            n++;
        }
    }
    dst[n] = '\0';
}

int wifi_link_bars(int rssi)
{
    if (rssi >= -55) {
        return 4;
    }
    if (rssi >= -66) {
        return 3;
    }
    if (rssi >= -77) {
        return 2;
    }
    if (rssi >= -88) {
        return 1;
    }
    return 0;
}

bool wifi_link_is_current(bool connected, const char *sta_ssid, const char *scan_ssid)
{
    if (!connected || sta_ssid == NULL || scan_ssid == NULL) {
        return false;
    }
    if (sta_ssid[0] == '\0' || scan_ssid[0] == '\0') {
        return false;
    }
    return strcmp(sta_ssid, scan_ssid) == 0;
}

void wifi_link_format_title(bool connected, const char *ssid, char *out, size_t out_len)
{
    if (out == NULL || out_len == 0) {
        return;
    }
    if (!connected) {
        copy_text(out, out_len, "Not connected");
        return;
    }
    if (ssid == NULL || ssid[0] == '\0') {
        copy_text(out, out_len, "Connected");
        return;
    }
    snprintf(out, out_len, "Connected to %s", ssid);
}

void wifi_link_format_detail(bool connected, int rssi, const char *ip, char *out, size_t out_len)
{
    char bars[5];
    int n;
    int i;
    if (out == NULL || out_len == 0) {
        return;
    }
    out[0] = '\0';
    if (!connected) {
        return;
    }
    n = wifi_link_bars(rssi);
    for (i = 0; i < 4; i++) {
        bars[i] = i < n ? '|' : '.';
    }
    bars[4] = '\0';
    if (ip != NULL && ip[0] != '\0') {
        snprintf(out, out_len, "%s  %d dBm\nIP %s", bars, rssi, ip);
    } else {
        snprintf(out, out_len, "%s  %d dBm", bars, rssi);
    }
}

void wifi_link_format_scan(const char *ssid, int rssi, bool open, bool current, char *out,
                           size_t out_len)
{
    const char *name = (ssid != NULL && ssid[0] != '\0') ? ssid : "";
    if (out == NULL || out_len == 0) {
        return;
    }
    if (current) {
        snprintf(out, out_len, "* %s  %d dBm%s", name, rssi, open ? "  open" : "");
    } else {
        snprintf(out, out_len, "%s  %d dBm%s", name, rssi, open ? "  open" : "");
    }
}
