#include "wifi_scan_list.h"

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

static void add_text(wifi_scan_list_t *list, const char *ssid, int rssi, int authmode)
{
    wifi_scan_list_add(list, (const uint8_t *)ssid, ssid != NULL ? strlen(ssid) : 0, rssi, authmode);
}

int main(void)
{
    wifi_scan_list_t list;
    wifi_scan_item_t item;
    uint8_t raw32[32];

    wifi_scan_list_reset(&list);
    expect("empty after reset", list.count == 0);

    add_text(&list, "", -40, 3);
    add_text(&list, NULL, -40, 3);
    expect("blank ssid is dropped", list.count == 0);

    add_text(&list, "alpha", -70, 3);
    add_text(&list, "bravo", -40, 0);
    add_text(&list, "alpha", -50, 3);
    add_text(&list, "alpha", -80, 3);
    expect("duplicate ssid keeps one row", list.count == 2);
    wifi_scan_list_sort(&list);
    expect("strongest first", wifi_scan_list_get(&list, 0, &item) && strcmp(item.ssid, "bravo") == 0 &&
                                  item.rssi == -40);
    expect("duplicate kept the stronger rssi",
           wifi_scan_list_get(&list, 1, &item) && strcmp(item.ssid, "alpha") == 0 && item.rssi == -50);
    expect("open network is marked open", wifi_scan_is_open(0) && wifi_scan_is_open(WIFI_SCAN_AUTH_OWE));
    expect("wpa2 needs a password", !wifi_scan_is_open(3));

    memset(raw32, 'x', sizeof(raw32));
    wifi_scan_list_reset(&list);
    wifi_scan_list_add(&list, raw32, sizeof(raw32), -30, 3);
    expect("32 byte ssid is stored and terminated",
           wifi_scan_list_get(&list, 0, &item) && strlen(item.ssid) == 32 && item.ssid[32] == '\0');

    wifi_scan_list_reset(&list);
    for (int i = 0; i < 20; i++) {
        char ssid[8];
        snprintf(ssid, sizeof(ssid), "n%02d", i);
        add_text(&list, ssid, -90 + i, 3);
    }
    expect("list caps at 15", list.count == WIFI_SCAN_KEEP);
    wifi_scan_list_sort(&list);
    expect("cap keeps the strongest", wifi_scan_list_get(&list, 0, &item) && item.rssi == -71);
    expect("weakest kept is the 15th strongest",
           wifi_scan_list_get(&list, 14, &item) && item.rssi == -85);
    expect("index past the end fails", !wifi_scan_list_get(&list, 15, &item));

    wifi_scan_list_reset(&list);
    add_text(&list, "cafe", -55, 0);
    expect("open auth is preserved", wifi_scan_list_get(&list, 0, &item) && item.authmode == 0);

    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("wifi scan list ok\n");
    return 0;
}
