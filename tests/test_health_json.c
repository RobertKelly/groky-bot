#include "health_json.h"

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
    char body[768];
    health_voice_t voice;
    int n = health_json(body, sizeof(body), 3, 42, "", "connecting", 1, "", "idle", NULL);
    expect("health json is written", n > 0);
    expect("health json reports ok", strstr(body, "\"ok\":true") != NULL);
    expect("health json reports the reset reason", strstr(body, "\"last_reset_reason\":3") != NULL);
    expect("health json reports uptime", strstr(body, "\"uptime_s\":42") != NULL);
    expect("health json reports an empty rollback reason", strstr(body, "\"last_rollback\":\"\"") != NULL);
    expect("health json reports a connecting tailnet", strstr(body, "\"tailnet\":\"connecting\"") != NULL);
    expect("health json reports the attempt count", strstr(body, "\"tailnet_attempts\":1") != NULL);
    expect("health json reports an empty ota error", strstr(body, "\"last_ota_error\":\"\"") != NULL);
    expect("health json reports an idle ota stage", strstr(body, "\"ota\":\"idle\"") != NULL);
    expect("health json reports empty timing", strstr(body, "\"trigger\":\"none\"") != NULL &&
                                                  strstr(body, "\"first_mic_ms\":0") != NULL);
    expect("health json reports empty playback", strstr(body, "\"underruns\":0") != NULL);
    n = health_json(body, sizeof(body), 3, 42, "tailnet", "connected", 0, "sha_mismatch", "staged", NULL);
    expect("health json reports the last rollback reason", n > 0 && strstr(body, "\"last_rollback\":\"tailnet\"") != NULL);
    expect("health json reports a connected tailnet", strstr(body, "\"tailnet\":\"connected\"") != NULL);
    expect("health json reports the last ota error", strstr(body, "\"last_ota_error\":\"sha_mismatch\"") != NULL);
    expect("health json reports a staged ota image", strstr(body, "\"ota\":\"staged\"") != NULL);
    n = health_json(body, sizeof(body), 3, 42, "tailnet gave up after 5 attempts", "gave_up", 5, "recv_timeout",
                    "receiving", NULL);
    expect("health json reports gave up", n > 0 && strstr(body, "\"tailnet\":\"gave_up\"") != NULL &&
                                              strstr(body, "\"tailnet_attempts\":5") != NULL);
    expect("health json reports a recv timeout ota error", strstr(body, "\"last_ota_error\":\"recv_timeout\"") != NULL);
    expect("health json reports a receiving ota stage", strstr(body, "\"ota\":\"receiving\"") != NULL);
    n = health_json(body, sizeof(body), 3, 42, NULL, NULL, -1, NULL, NULL, NULL);
    expect("a missing rollback reason is empty", n > 0 && strstr(body, "\"last_rollback\":\"\"") != NULL);
    expect("a missing tailnet status is connecting", strstr(body, "\"tailnet\":\"connecting\"") != NULL);
    expect("a negative attempt count is zero", strstr(body, "\"tailnet_attempts\":0") != NULL);
    expect("a missing ota error is empty", strstr(body, "\"last_ota_error\":\"\"") != NULL);
    expect("a missing ota stage is idle", strstr(body, "\"ota\":\"idle\"") != NULL);

    memset(&voice, 0, sizeof(voice));
    voice.trigger = "wake";
    voice.token_ms = 12;
    voice.dns_ms = 3;
    voice.tcp_ms = 40;
    voice.tls_ms = 80;
    voice.tls_resumed = 1;
    voice.ws_ms = 95;
    voice.update_ms = 110;
    voice.ready_ms = 180;
    voice.first_mic_ms = 210;
    voice.first_play_ms = 1450;
    voice.underruns = 2;
    voice.ring_low_ms = 15;
    voice.high_ms = 420;
    voice.i2s_timeouts = 1;
    voice.i2s_fails = 0;
    voice.input_transport = "binary";
    n = health_json(body, sizeof(body), 3, 42, "", "connected", 0, "", "idle", &voice);
    expect("health json reports the wake trigger", n > 0 && strstr(body, "\"trigger\":\"wake\"") != NULL);
    expect("health json reports first mic and play", strstr(body, "\"first_mic_ms\":210") != NULL &&
                                                         strstr(body, "\"first_play_ms\":1450") != NULL);
    expect("health json reports connect phases", strstr(body, "\"token_ms\":12") != NULL &&
                                                     strstr(body, "\"ready_ms\":180") != NULL);
    expect("health json reports playback stats", strstr(body, "\"underruns\":2") != NULL &&
                                                     strstr(body, "\"ring_low_ms\":15") != NULL &&
                                                     strstr(body, "\"high_ms\":420") != NULL);
    expect("health json reports binary input", strstr(body, "\"input_transport\":\"binary\"") != NULL);

    expect("a short buffer is refused", health_json(body, 8, 1, 1, "", "connecting", 0, "", "idle", NULL) < 0);
    expect("a null buffer is refused", health_json(NULL, 256, 1, 1, "", "connecting", 0, "", "idle", NULL) < 0);

    if (g_failed) {
        fprintf(stderr, "%d health json checks failed\n", g_failed);
        return 1;
    }
    printf("health json checks passed\n");
    return 0;
}
