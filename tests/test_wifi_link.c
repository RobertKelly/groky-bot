#include "wifi_link.h"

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

int main(void)
{
    char title[WIFI_LINK_TITLE_MAX];
    char detail[WIFI_LINK_DETAIL_MAX];
    char scan[WIFI_LINK_SCAN_MAX];
    char tiny[8];
    char ip[16];

    wifi_link_format_title(false, "alpha", title, sizeof(title));
    expect("offline title is not connected", strcmp(title, "Not connected") == 0);
    wifi_link_format_detail(false, -40, "0.0.0.0", detail, sizeof(detail));
    expect("offline detail is empty", detail[0] == '\0');

    wifi_link_format_title(true, "alpha", title, sizeof(title));
    expect("online title names the network", strcmp(title, "Connected to alpha") == 0);
    wifi_link_format_title(true, "", title, sizeof(title));
    expect("online without a name still says connected", strcmp(title, "Connected") == 0);
    wifi_link_format_title(true, NULL, title, sizeof(title));
    expect("null ssid is treated as unnamed", strcmp(title, "Connected") == 0);

    snprintf(ip, sizeof(ip), "%u.%u.%u.%u", 192u, 0u, 2u, 10u);
    wifi_link_format_detail(true, -50, ip, detail, sizeof(detail));
    expect("strong signal shows four bars rssi and ip", strcmp(detail, "||||  -50 dBm\nIP 192.0.2.10") == 0);
    wifi_link_format_detail(true, -60, ip, detail, sizeof(detail));
    expect("good signal shows three bars", strcmp(detail, "|||.  -60 dBm\nIP 192.0.2.10") == 0);
    wifi_link_format_detail(true, -70, NULL, detail, sizeof(detail));
    expect("fair signal without an ip omits the address", strcmp(detail, "||..  -70 dBm") == 0);
    wifi_link_format_detail(true, -80, "", detail, sizeof(detail));
    expect("weak signal shows one bar", strcmp(detail, "|...  -80 dBm") == 0);
    wifi_link_format_detail(true, -95, ip, detail, sizeof(detail));
    expect("very weak signal shows empty bars", strcmp(detail, "....  -95 dBm\nIP 192.0.2.10") == 0);

    expect("bars floor at four", wifi_link_bars(-40) == 4 && wifi_link_bars(-55) == 4);
    expect("bars step down with rssi", wifi_link_bars(-56) == 3 && wifi_link_bars(-66) == 3 &&
                                          wifi_link_bars(-67) == 2 && wifi_link_bars(-77) == 2 &&
                                          wifi_link_bars(-78) == 1 && wifi_link_bars(-88) == 1 &&
                                          wifi_link_bars(-89) == 0);

    expect("matching ssid is current", wifi_link_is_current(true, "alpha", "alpha"));
    expect("other ssid is not current", !wifi_link_is_current(true, "alpha", "bravo"));
    expect("offline never marks a scan row", !wifi_link_is_current(false, "alpha", "alpha"));
    expect("blank names are not current", !wifi_link_is_current(true, "", "alpha") &&
                                              !wifi_link_is_current(true, "alpha", "") &&
                                              !wifi_link_is_current(true, NULL, "alpha"));

    wifi_link_format_scan("alpha", -48, false, false, scan, sizeof(scan));
    expect("plain scan row", strcmp(scan, "alpha  -48 dBm") == 0);
    wifi_link_format_scan("cafe", -55, true, false, scan, sizeof(scan));
    expect("open scan row", strcmp(scan, "cafe  -55 dBm  open") == 0);
    wifi_link_format_scan("alpha", -48, false, true, scan, sizeof(scan));
    expect("current scan row is marked", strcmp(scan, "* alpha  -48 dBm") == 0);
    wifi_link_format_scan("cafe", -55, true, true, scan, sizeof(scan));
    expect("current open scan row keeps both marks", strcmp(scan, "* cafe  -55 dBm  open") == 0);

    wifi_link_format_title(true, "abcdefghijklmnopqrstuvwxyz012345", tiny, sizeof(tiny));
    expect("short title buffer stays terminated", tiny[sizeof(tiny) - 1] == '\0' && strlen(tiny) == sizeof(tiny) - 1);
    wifi_link_format_detail(true, -50, ip, tiny, sizeof(tiny));
    expect("short detail buffer stays terminated", tiny[sizeof(tiny) - 1] == '\0');
    wifi_link_format_title(false, NULL, NULL, 8);
    wifi_link_format_detail(true, -50, ip, NULL, 8);
    expect("null outputs are ignored", 1);

    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("wifi link ok\n");
    return 0;
}
