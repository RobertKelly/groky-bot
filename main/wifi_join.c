#include "wifi_join.h"

#include <stddef.h>

void wifi_join_reset(wifi_join_t *join)
{
    if (join == NULL) {
        return;
    }
    join->state = WIFI_JOIN_IDLE;
    join->fails = 0;
    join->ignore_leave = false;
    join->started_ms = 0;
}

void wifi_join_begin(wifi_join_t *join, bool leave_first, int64_t now_ms)
{
    if (join == NULL) {
        return;
    }
    join->state = WIFI_JOIN_PENDING;
    join->fails = 0;
    join->ignore_leave = leave_first;
    join->started_ms = now_ms;
}

bool wifi_join_reason_is_auth(int reason)
{
    return reason == WIFI_JOIN_REASON_AUTH_FAIL || reason == WIFI_JOIN_REASON_4WAY_TIMEOUT ||
           reason == WIFI_JOIN_REASON_HANDSHAKE_TIMEOUT || reason == WIFI_JOIN_REASON_MIC_FAILURE;
}

wifi_join_act_t wifi_join_on_disconnect(wifi_join_t *join, int reason)
{
    if (join == NULL) {
        return WIFI_JOIN_ACT_NONE;
    }
    if (join->ignore_leave) {
        join->ignore_leave = false;
        if (join->state == WIFI_JOIN_PENDING) {
            return WIFI_JOIN_ACT_CONNECT;
        }
        return WIFI_JOIN_ACT_NONE;
    }
    if (join->state != WIFI_JOIN_PENDING) {
        return WIFI_JOIN_ACT_NONE;
    }
    join->fails++;
    if (wifi_join_reason_is_auth(reason)) {
        join->state = WIFI_JOIN_FAIL_AUTH;
        return WIFI_JOIN_ACT_NONE;
    }
    if (join->fails >= WIFI_JOIN_MAX_FAILS) {
        join->state = WIFI_JOIN_FAIL;
        return WIFI_JOIN_ACT_NONE;
    }
    return WIFI_JOIN_ACT_CONNECT;
}

void wifi_join_on_got_ip(wifi_join_t *join)
{
    if (join == NULL) {
        return;
    }
    join->state = WIFI_JOIN_OK;
    join->fails = 0;
    join->ignore_leave = false;
}

void wifi_join_on_error(wifi_join_t *join)
{
    if (join == NULL) {
        return;
    }
    join->state = WIFI_JOIN_FAIL;
    join->ignore_leave = false;
}

bool wifi_join_on_tick(wifi_join_t *join, int64_t now_ms)
{
    if (join == NULL || join->state != WIFI_JOIN_PENDING) {
        return false;
    }
    if (now_ms - join->started_ms < WIFI_JOIN_TIMEOUT_MS) {
        return false;
    }
    join->state = WIFI_JOIN_FAIL;
    join->ignore_leave = false;
    return true;
}

wifi_join_state_t wifi_join_state(const wifi_join_t *join)
{
    if (join == NULL) {
        return WIFI_JOIN_IDLE;
    }
    return join->state;
}
