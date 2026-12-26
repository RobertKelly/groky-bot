#pragma once

#include <stdbool.h>
#include <stddef.h>

#define WIFI_LINK_SSID_MAX 32
#define WIFI_LINK_IP_MAX 15
#define WIFI_LINK_TITLE_MAX 48
#define WIFI_LINK_DETAIL_MAX 40
#define WIFI_LINK_SCAN_MAX 64

int wifi_link_bars(int rssi);
bool wifi_link_is_current(bool connected, const char *sta_ssid, const char *scan_ssid);
void wifi_link_format_title(bool connected, const char *ssid, char *out, size_t out_len);
void wifi_link_format_detail(bool connected, int rssi, const char *ip, char *out, size_t out_len);
void wifi_link_format_scan(const char *ssid, int rssi, bool open, bool current, char *out,
                           size_t out_len);
