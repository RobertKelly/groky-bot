#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "tailnet_login.h"

/* Tailnet (MicroLink). The voice path does not use the tailnet. Started once the station has an IP; a failure to start
 * (low memory, no task) is logged and the rest of the firmware carries on.
 * Registration is an interactive login (no auth key anywhere): the login
 * URL goes to the serial log, a QR on the glass and GET /tailscale, only
 * while the login is pending. MicroLink keeps the node keys in NVS, so the
 * login is needed once. */

/* Called from the Wi-Fi services task once the station has an IP.
 * Returns at once; MicroLink is brought up on its own task. Idempotent. */
void tailnet_start(void);
void tailnet_retry_now(void);
void tailnet_on_wifi(void);
bool tailnet_gave_up(void);
int tailnet_start_attempts(void);
const char *tailnet_link_status(void);

/* A MagicDNS name, 253 characters plus the NUL (MICROLINK_DNS_NAME_MAX). */
#define TAILNET_DNS_NAME_MAX 254

typedef struct {
    tailnet_phase_t phase;
    uint32_t ip;                 /* tailnet IP (host order) or 0 */
    /* Our MagicDNS name ("groky.example-tailnet.ts.net", no trailing dot)
     * while connected and known, else "". Checked by MicroLink
     * (ml_dns_name_normalize): LDH labels and dots only. */
    char dns_name[TAILNET_DNS_NAME_MAX];
    char url[TAILNET_URL_MAX];   /* login URL, "" unless a login is pending */
    char note[64];               /* why the tailnet is off, or "" */
} tailnet_snapshot_t;

/* Thread-safe copy of the current state (any task, LVGL included). The
 * struct is about 600 bytes: keep long-lived copies in PSRAM. */
void tailnet_snapshot(tailnet_snapshot_t *out);

uint32_t tailnet_resolve(const char *name);
