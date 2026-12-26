#include "wifi_scan_list.h"

#include <stddef.h>
#include <string.h>

static void copy_ssid(char *dst, const uint8_t *raw, size_t raw_len)
{
    size_t n = 0;
    if (raw != NULL) {
        while (n < raw_len && n < WIFI_SCAN_SSID_MAX && raw[n] != 0) {
            dst[n] = (char)raw[n];
            n++;
        }
    }
    dst[n] = '\0';
}

static int weakest_index(const wifi_scan_list_t *list)
{
    int weak = 0;
    for (int i = 1; i < list->count; i++) {
        if (list->items[i].rssi < list->items[weak].rssi) {
            weak = i;
        }
    }
    return weak;
}

void wifi_scan_list_reset(wifi_scan_list_t *list)
{
    if (list == NULL) {
        return;
    }
    memset(list, 0, sizeof(*list));
}

bool wifi_scan_is_open(int authmode)
{
    return authmode == WIFI_SCAN_AUTH_OPEN || authmode == WIFI_SCAN_AUTH_OWE;
}

void wifi_scan_list_add(wifi_scan_list_t *list, const uint8_t *raw_ssid, size_t raw_len, int rssi,
                        int authmode)
{
    char ssid[WIFI_SCAN_SSID_MAX + 1];
    if (list == NULL) {
        return;
    }
    copy_ssid(ssid, raw_ssid, raw_len);
    if (ssid[0] == '\0') {
        return;
    }
    for (int i = 0; i < list->count; i++) {
        if (strcmp(list->items[i].ssid, ssid) == 0) {
            if (rssi > list->items[i].rssi) {
                list->items[i].rssi = rssi;
                list->items[i].authmode = authmode;
            }
            return;
        }
    }
    if (list->count < WIFI_SCAN_KEEP) {
        memcpy(list->items[list->count].ssid, ssid, sizeof(ssid));
        list->items[list->count].rssi = rssi;
        list->items[list->count].authmode = authmode;
        list->count++;
        return;
    }
    int weak = weakest_index(list);
    if (rssi > list->items[weak].rssi) {
        memcpy(list->items[weak].ssid, ssid, sizeof(ssid));
        list->items[weak].rssi = rssi;
        list->items[weak].authmode = authmode;
    }
}

void wifi_scan_list_sort(wifi_scan_list_t *list)
{
    if (list == NULL || list->count < 2) {
        return;
    }
    for (int i = 1; i < list->count; i++) {
        wifi_scan_item_t key = list->items[i];
        int j = i - 1;
        while (j >= 0 && list->items[j].rssi < key.rssi) {
            list->items[j + 1] = list->items[j];
            j--;
        }
        list->items[j + 1] = key;
    }
}

bool wifi_scan_list_get(const wifi_scan_list_t *list, int index, wifi_scan_item_t *out)
{
    if (list == NULL || out == NULL || index < 0 || index >= list->count) {
        return false;
    }
    *out = list->items[index];
    return true;
}
