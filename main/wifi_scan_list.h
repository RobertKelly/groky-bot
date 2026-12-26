#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WIFI_SCAN_SSID_MAX 32
#define WIFI_SCAN_KEEP 15
#define WIFI_SCAN_AUTH_OPEN 0
#define WIFI_SCAN_AUTH_OWE 9

typedef struct {
    char ssid[WIFI_SCAN_SSID_MAX + 1];
    int rssi;
    int authmode;
} wifi_scan_item_t;

typedef struct {
    wifi_scan_item_t items[WIFI_SCAN_KEEP];
    int count;
} wifi_scan_list_t;

void wifi_scan_list_reset(wifi_scan_list_t *list);
void wifi_scan_list_add(wifi_scan_list_t *list, const uint8_t *raw_ssid, size_t raw_len, int rssi,
                        int authmode);
void wifi_scan_list_sort(wifi_scan_list_t *list);
bool wifi_scan_is_open(int authmode);
bool wifi_scan_list_get(const wifi_scan_list_t *list, int index, wifi_scan_item_t *out);
