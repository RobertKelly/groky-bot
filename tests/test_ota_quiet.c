#include "ota_quiet.h"

#include <stdio.h>
#include <string.h>

static int g_failed;
static char g_log[256];
static int g_log_n;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

static void note(const char *step)
{
    size_t n = strlen(step);
    if (g_log_n > 0 && g_log_n + 1 < (int)sizeof(g_log)) {
        g_log[g_log_n++] = ',';
    }
    if (g_log_n + (int)n < (int)sizeof(g_log)) {
        memcpy(g_log + g_log_n, step, n);
        g_log_n += (int)n;
        g_log[g_log_n] = '\0';
    }
}

static void io_play(void)
{
    note("play");
}

static void io_wait(void)
{
    note("wait");
}

static void io_stop(void)
{
    note("stop");
}

static void io_flush(void)
{
    note("flush");
}

static void io_amp(int level)
{
    note(level ? "amp1" : "amp0");
}

static void io_pause(int paused)
{
    note(paused ? "pause" : "resume");
}

static void io_restore(void)
{
    note("restore");
}

static void bind_io(void)
{
    ota_quiet_io_t io = {
        .play_updating = io_play,
        .wait_playback = io_wait,
        .stop_audio = io_stop,
        .flush_i2s = io_flush,
        .set_amp = io_amp,
        .pause_heavy = io_pause,
        .restore_audio = io_restore,
    };
    ota_quiet_bind(&io);
}

int main(void)
{
    ota_quiet_t q;

    bind_io();
    ota_quiet_init(&q);
    expect("idle leaves audio running", q.phase == OTA_QUIET_IDLE && q.audio_running && !q.muted &&
                                           q.amp_level == 1 && q.heavy_running);
    expect("idle still allows playback", ota_quiet_audio_allowed(&q));
    expect("amp enable pin is GPIO53", OTA_QUIET_AMP_GPIO == 53);

    g_log_n = 0;
    g_log[0] = '\0';
    ota_quiet_begin(&q);
    expect("OTA start plays the updating sound then waits", strcmp(g_log, "play,wait,stop,flush,amp0,pause") == 0);
    expect("OTA start mutes and stops audio", q.muted && !q.audio_running && q.i2s_flushed);
    expect("OTA start drives the amp enable low", q.amp_level == 0);
    expect("OTA start pauses wake-word and AEC work", !q.heavy_running);
    expect("held OTA blocks new playback", ota_quiet_held(&q) && !ota_quiet_audio_allowed(&q));

    g_log_n = 0;
    g_log[0] = '\0';
    ota_quiet_begin(&q);
    expect("a second start while held is ignored", g_log[0] == '\0' && ota_quiet_held(&q));

    g_log_n = 0;
    g_log[0] = '\0';
    ota_quiet_abort(&q);
    expect("abort restores heavy tasks, amp, then audio", strcmp(g_log, "resume,amp1,restore") == 0);
    expect("abort restores audio playback", q.phase == OTA_QUIET_IDLE && q.audio_running && !q.muted &&
                                              q.amp_level == 1 && q.heavy_running && !q.i2s_flushed);
    expect("after abort playback is allowed again", ota_quiet_audio_allowed(&q));

    g_log_n = 0;
    g_log[0] = '\0';
    ota_quiet_abort(&q);
    expect("abort while idle does nothing", g_log[0] == '\0' && q.phase == OTA_QUIET_IDLE);

    ota_quiet_begin(&q);
    expect("a later OTA can hold again", ota_quiet_held(&q) && q.amp_level == 0 && !q.audio_running);
    ota_quiet_abort(&q);

    expect("progress stays hidden when idle", ota_quiet_shown_progress(-1, 40) == -1);
    expect("first progress sample is shown", ota_quiet_shown_progress(0, -1) == 0);
    expect("small progress steps keep the last ring", ota_quiet_shown_progress(7, 0) == 0);
    expect("a 1 percent step updates the ring", ota_quiet_shown_progress(10, 0) == 10);
    expect("the finished ring is always shown", ota_quiet_shown_progress(1000, 990) == 1000);
    expect("progress past the end clamps", ota_quiet_shown_progress(1400, 990) == 1000);

    expect("writes split into 4 KiB chunks", ota_quiet_write_chunk(16384) == 4096);
    expect("a short tail writes as-is", ota_quiet_write_chunk(100) == 100);
    expect("an empty write stays empty", ota_quiet_write_chunk(0) == 0);

    ota_quiet_init(NULL);
    ota_quiet_begin(NULL);
    ota_quiet_abort(NULL);
    expect("null quiet state is ignored", !ota_quiet_held(NULL) && ota_quiet_audio_allowed(NULL));

    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("ota_quiet tests passed\n");
    return 0;
}
