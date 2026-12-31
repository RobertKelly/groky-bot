#include "crash_store.h"
#include "health_json.h"
#include "wake_hist.h"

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
    char body[HEALTH_JSON_MAX];
    health_voice_t voice;
    int n;
    wake_hist_reset();
    crash_store_reset();
    n = health_json(body, sizeof(body), 3, 42, "", "connecting", 1, "", "idle", NULL);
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
    expect("health json reports empty face render", strstr(body, "\"render_ms\":0") != NULL &&
                                                        strstr(body, "\"fps\":0") != NULL &&
                                                        strstr(body, "\"inv\":0") != NULL);
    expect("health json reports an empty wake history", strstr(body, "\"wakes\":[]") != NULL);
    expect("health json reports Groky as the selected bot", strstr(body, "\"selected_bot\":\"groky\"") != NULL);
    expect("health json reports an empty last session error", strstr(body, "\"last_session_error\":\"\"") != NULL);
    expect("health json reports that wake history does not span a reboot",
           strstr(body, "\"wakes_span_reboot\":false") != NULL);
    expect("health json reports a null last crash when none is stored", strstr(body, "\"last_crash\":null") != NULL);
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
    voice.render_ms = 6;
    voice.face_fps = 28;
    voice.face_inv = 4;
    voice.input_transport = "binary";
    voice.selected_bot = "groky";
    voice.last_session_error = "bad \"session.update\"";
    n = health_json(body, sizeof(body), 3, 42, "", "connected", 0, "", "idle", &voice);
    expect("health json reports the wake trigger", n > 0 && strstr(body, "\"trigger\":\"wake\"") != NULL);
    expect("health json reports first mic and play", strstr(body, "\"first_mic_ms\":210") != NULL &&
                                                         strstr(body, "\"first_play_ms\":1450") != NULL);
    expect("health json reports connect phases", strstr(body, "\"token_ms\":12") != NULL &&
                                                     strstr(body, "\"ready_ms\":180") != NULL);
    expect("health json reports playback stats", strstr(body, "\"underruns\":2") != NULL &&
                                                     strstr(body, "\"ring_low_ms\":15") != NULL &&
                                                     strstr(body, "\"high_ms\":420") != NULL);
    expect("health json reports face render time", strstr(body, "\"render_ms\":6") != NULL &&
                                                       strstr(body, "\"fps\":28") != NULL &&
                                                       strstr(body, "\"inv\":4") != NULL);
    expect("health json reports binary input", strstr(body, "\"input_transport\":\"binary\"") != NULL);
    expect("health json escapes the last session error",
           strstr(body, "\"last_session_error\":\"bad \\\"session.update\\\"\"") != NULL);

    wake_hist_reset();
    wake_hist_set_clock(1700000400, 9000);
    wake_hist_add(WAKE_HIST_WAKE, "Hey Groky", 981, 966, 960, 0);
    wake_hist_observe(1, "Hey Grok Bot", 940, 840, 970, 0);
    n = health_json(body, sizeof(body), 3, 42, "", "connected", 0, "", "idle", NULL);
    expect("health json lists wake history newest first",
           n > 0 && strstr(body, "\"wakes\":[") != NULL && strstr(body, "\"kind\":\"wake\"") != NULL &&
               strstr(body, "\"label\":\"Hey Grok Bot\"") != NULL &&
               strstr(body, "\"label\":\"Hey Grok Bot\"") < strstr(body, "\"label\":\"Hey Groky\""));
    expect("health json keeps existing fields when wakes are present",
           strstr(body, "\"ok\":true") != NULL && strstr(body, "\"uptime_s\":42") != NULL &&
               strstr(body, "\"input_transport\":\"json\"") != NULL);
    expect("health json flags a near miss", strstr(body, "\"near_miss\":true") != NULL);
    expect("health json reports wake scores",
           strstr(body, "\"peak\":981") != NULL && strstr(body, "\"avg\":966") != NULL &&
               strstr(body, "\"cutoff\":960") != NULL);
    expect("health json reports wake timestamps",
           strstr(body, "\"epoch\":1700000400") != NULL && strstr(body, "\"uptime_ms\":9000") != NULL);

    {
        crash_record_t crash;
        unsigned char blob[4096];
        int packed;
        crash_record_clear(&crash);
        crash.reset_reason = 4;
        snprintf(crash.panic_reason, sizeof(crash.panic_reason), "Illegal instruction");
        snprintf(crash.task, sizeof(crash.task), "wake");
        crash.pc = 0x4008abcd;
        crash.backtrace[0] = 0x4008abcd;
        crash.backtrace[1] = 0x40081234;
        crash.backtrace_len = 2;
        snprintf(crash.version, sizeof(crash.version), "v20261230-abcdef0");
        crash.uptime_s = 77;
        crash.boot_count = 4;
        crash.epoch_s = 1700000500;
        crash.seq = 1;
        crash_record_seal(&crash);
        crash_store_set(&crash);
        packed = wake_hist_pack(blob, sizeof(blob));
        wake_hist_reset();
        expect("health test packed wake history", packed > 0 && wake_hist_unpack(blob, (size_t)packed) == 0);
        n = health_json(body, sizeof(body), 4, 5, "", "connected", 0, "", "idle", NULL);
        expect("health json keeps existing fields after a crash",
               n > 0 && strstr(body, "\"ok\":true") != NULL && strstr(body, "\"last_reset_reason\":4") != NULL &&
                   strstr(body, "\"wakes\":[") != NULL);
        expect("health json reports that wake history spans a reboot",
               strstr(body, "\"wakes_span_reboot\":true") != NULL);
        expect("health json reports last crash panic details",
               strstr(body, "\"last_crash\":{") != NULL && strstr(body, "\"reset_reason_name\":\"panic\"") != NULL &&
                   strstr(body, "\"panic_reason\":\"Illegal instruction\"") != NULL &&
                   strstr(body, "\"task\":\"wake\"") != NULL && strstr(body, "\"pc\":\"0x4008abcd\"") != NULL &&
                   strstr(body, "\"0x40081234\"") != NULL);
        expect("health json reports crash version uptime and boot count",
               strstr(body, "\"version\":\"v20261230-abcdef0\"") != NULL && strstr(body, "\"uptime_s\":77") != NULL &&
                   strstr(body, "\"boot_count\":4") != NULL);
        crash_store_reset();
        wake_hist_reset();
    }

    expect("a short buffer is refused", health_json(body, 8, 1, 1, "", "connecting", 0, "", "idle", NULL) < 0);
    expect("a null buffer is refused", health_json(NULL, 256, 1, 1, "", "connecting", 0, "", "idle", NULL) < 0);

    if (g_failed) {
        fprintf(stderr, "%d health json checks failed\n", g_failed);
        return 1;
    }
    printf("health json checks passed\n");
    return 0;
}
