#include "wifi_join.h"

#include <stdio.h>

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
    wifi_join_t join;

    wifi_join_reset(&join);
    expect("starts idle", wifi_join_state(&join) == WIFI_JOIN_IDLE);

    wifi_join_begin(&join, true, 1000);
    expect("join is pending", wifi_join_state(&join) == WIFI_JOIN_PENDING);
    expect("own leave asks to connect",
           wifi_join_on_disconnect(&join, WIFI_JOIN_REASON_ASSOC_LEAVE) == WIFI_JOIN_ACT_CONNECT);
    expect("own leave is not a failure", wifi_join_state(&join) == WIFI_JOIN_PENDING);
    wifi_join_on_got_ip(&join);
    expect("got ip is success", wifi_join_state(&join) == WIFI_JOIN_OK);

    wifi_join_begin(&join, false, 2000);
    expect("wrong password fails at once",
           wifi_join_on_disconnect(&join, WIFI_JOIN_REASON_AUTH_FAIL) == WIFI_JOIN_ACT_NONE &&
               wifi_join_state(&join) == WIFI_JOIN_FAIL_AUTH);
    expect("auth reasons", wifi_join_reason_is_auth(WIFI_JOIN_REASON_4WAY_TIMEOUT) &&
                               wifi_join_reason_is_auth(WIFI_JOIN_REASON_HANDSHAKE_TIMEOUT) &&
                               wifi_join_reason_is_auth(WIFI_JOIN_REASON_MIC_FAILURE) &&
                               !wifi_join_reason_is_auth(WIFI_JOIN_REASON_NO_AP));

    wifi_join_begin(&join, false, 3000);
    expect("missing ap retries",
           wifi_join_on_disconnect(&join, WIFI_JOIN_REASON_NO_AP) == WIFI_JOIN_ACT_CONNECT &&
               wifi_join_state(&join) == WIFI_JOIN_PENDING);
    wifi_join_on_disconnect(&join, WIFI_JOIN_REASON_NO_AP);
    wifi_join_on_disconnect(&join, WIFI_JOIN_REASON_NO_AP);
    expect("fourth miss fails",
           wifi_join_on_disconnect(&join, WIFI_JOIN_REASON_NO_AP) == WIFI_JOIN_ACT_NONE &&
               wifi_join_state(&join) == WIFI_JOIN_FAIL);

    wifi_join_begin(&join, false, 4000);
    expect("no timeout before the limit", !wifi_join_on_tick(&join, 4000 + WIFI_JOIN_TIMEOUT_MS - 1));
    expect("timeout fails the join", wifi_join_on_tick(&join, 4000 + WIFI_JOIN_TIMEOUT_MS) &&
                                         wifi_join_state(&join) == WIFI_JOIN_FAIL);
    expect("timeout is idle after success path stays put", !wifi_join_on_tick(&join, 90000));

    wifi_join_begin(&join, false, 5000);
    wifi_join_on_error(&join);
    expect("start error is a failure", wifi_join_state(&join) == WIFI_JOIN_FAIL);

    wifi_join_begin(&join, true, 6000);
    wifi_join_on_got_ip(&join);
    expect("leave flag does not survive success",
           wifi_join_on_disconnect(&join, WIFI_JOIN_REASON_ASSOC_LEAVE) == WIFI_JOIN_ACT_NONE &&
               wifi_join_state(&join) == WIFI_JOIN_OK);

    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("wifi join ok\n");
    return 0;
}
