#pragma once

#include <stdbool.h>
#include <stdint.h>

#define WIFI_JOIN_MAX_FAILS 4
#define WIFI_JOIN_TIMEOUT_MS 20000

#define WIFI_JOIN_REASON_ASSOC_LEAVE 8
#define WIFI_JOIN_REASON_4WAY_TIMEOUT 15
#define WIFI_JOIN_REASON_MIC_FAILURE 14
#define WIFI_JOIN_REASON_NO_AP 201
#define WIFI_JOIN_REASON_AUTH_FAIL 202
#define WIFI_JOIN_REASON_HANDSHAKE_TIMEOUT 204

typedef enum {
    WIFI_JOIN_IDLE = 0,
    WIFI_JOIN_PENDING,
    WIFI_JOIN_OK,
    WIFI_JOIN_FAIL,
    WIFI_JOIN_FAIL_AUTH,
} wifi_join_state_t;

typedef enum {
    WIFI_JOIN_ACT_NONE = 0,
    WIFI_JOIN_ACT_CONNECT,
} wifi_join_act_t;

typedef struct {
    wifi_join_state_t state;
    int fails;
    bool ignore_leave;
    int64_t started_ms;
} wifi_join_t;

void wifi_join_reset(wifi_join_t *join);
void wifi_join_begin(wifi_join_t *join, bool leave_first, int64_t now_ms);
wifi_join_act_t wifi_join_on_disconnect(wifi_join_t *join, int reason);
void wifi_join_on_got_ip(wifi_join_t *join);
void wifi_join_on_error(wifi_join_t *join);
bool wifi_join_on_tick(wifi_join_t *join, int64_t now_ms);
bool wifi_join_reason_is_auth(int reason);
wifi_join_state_t wifi_join_state(const wifi_join_t *join);
