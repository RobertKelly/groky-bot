#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "wifi_join.h"

void wifi_mgr_start(void);

/* SDIO dropped a read. Logs DMA and, if nothing arrives for a few
 * seconds, reconnects the station. */
void groky_sdio_rx_dropped(uint32_t len);
/* A websocket or HTTPS exchange got through after a drop. */
void wifi_mgr_note_transport_ok(void);

/* Save the network, leave SoftAP, and join as a station. */
void wifi_mgr_join(const char *ssid, const char *password);
bool wifi_mgr_connected(void);
/* 0 when the station is not associated. */
int wifi_mgr_rssi(void);
bool wifi_mgr_sta_ssid(char *ssid, size_t ssid_len);
bool wifi_mgr_sta_ip(char *ip, size_t ip_len);

wifi_join_state_t wifi_mgr_join_state(void);

typedef enum {
    WIFI_SCAN_IDLE = 0,
    WIFI_SCAN_RUNNING,
    WIFI_SCAN_DONE,
    WIFI_SCAN_FAILED,
} wifi_scan_state_t;

/* Non-blocking. The radio must be STA or APSTA; an AP-only SoftAP is
 * switched to APSTA first. Results arrive on WIFI_EVENT_SCAN_DONE. */
esp_err_t wifi_mgr_scan_start(void);
void wifi_mgr_scan_release(void);
wifi_scan_state_t wifi_mgr_scan_state(void);
int wifi_mgr_scan_count(void);
bool wifi_mgr_scan_ap(int index, char *ssid, size_t ssid_len, int *rssi, int *authmode);

/* True once SNTP has set the clock. HTTPS calls need this. */
bool wifi_mgr_wait_time(uint32_t timeout_ms);
bool wifi_mgr_time_ready(void);
