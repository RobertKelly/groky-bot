#include "ota_quiet.h"

#include <stddef.h>

static ota_quiet_io_t s_io;

static void call_play_updating(void)
{
    if (s_io.play_updating != NULL) {
        s_io.play_updating();
    }
}

static void call_wait_playback(void)
{
    if (s_io.wait_playback != NULL) {
        s_io.wait_playback();
    }
}

static void call_stop_audio(void)
{
    if (s_io.stop_audio != NULL) {
        s_io.stop_audio();
    }
}

static void call_flush_i2s(void)
{
    if (s_io.flush_i2s != NULL) {
        s_io.flush_i2s();
    }
}

static void call_set_amp(int level)
{
    if (s_io.set_amp != NULL) {
        s_io.set_amp(level);
    }
}

static void call_pause_heavy(int paused)
{
    if (s_io.pause_heavy != NULL) {
        s_io.pause_heavy(paused);
    }
}

static void call_restore_audio(void)
{
    if (s_io.restore_audio != NULL) {
        s_io.restore_audio();
    }
}

void ota_quiet_init(ota_quiet_t *q)
{
    if (q == NULL) {
        return;
    }
    q->phase = OTA_QUIET_IDLE;
    q->amp_level = 1;
    q->audio_running = 1;
    q->heavy_running = 1;
    q->muted = 0;
    q->i2s_flushed = 0;
}

void ota_quiet_bind(const ota_quiet_io_t *io)
{
    if (io == NULL) {
        s_io.play_updating = NULL;
        s_io.wait_playback = NULL;
        s_io.stop_audio = NULL;
        s_io.flush_i2s = NULL;
        s_io.set_amp = NULL;
        s_io.pause_heavy = NULL;
        s_io.restore_audio = NULL;
        return;
    }
    s_io = *io;
}

void ota_quiet_begin(ota_quiet_t *q)
{
    if (q == NULL || q->phase == OTA_QUIET_HELD) {
        return;
    }
    q->phase = OTA_QUIET_SOUND;
    call_play_updating();
    call_wait_playback();
    call_stop_audio();
    q->audio_running = 0;
    q->muted = 1;
    call_flush_i2s();
    q->i2s_flushed = 1;
    call_set_amp(0);
    q->amp_level = 0;
    call_pause_heavy(1);
    q->heavy_running = 0;
    q->phase = OTA_QUIET_HELD;
}

void ota_quiet_abort(ota_quiet_t *q)
{
    if (q == NULL || q->phase == OTA_QUIET_IDLE) {
        return;
    }
    call_pause_heavy(0);
    q->heavy_running = 1;
    call_set_amp(1);
    q->amp_level = 1;
    call_restore_audio();
    q->audio_running = 1;
    q->muted = 0;
    q->i2s_flushed = 0;
    q->phase = OTA_QUIET_IDLE;
}

bool ota_quiet_held(const ota_quiet_t *q)
{
    return q != NULL && q->phase == OTA_QUIET_HELD;
}

int ota_quiet_shown_progress(int permille, int last_shown)
{
    if (permille < 0) {
        return -1;
    }
    if (permille > 1000) {
        permille = 1000;
    }
    if (last_shown < 0) {
        return permille;
    }
    if (permille == 0 || permille >= 1000) {
        return permille;
    }
    if (permille >= last_shown + OTA_PROGRESS_STEP || permille + OTA_PROGRESS_STEP <= last_shown) {
        return permille;
    }
    return last_shown;
}

size_t ota_quiet_write_chunk(size_t remaining)
{
    if (remaining == 0) {
        return 0;
    }
    if (remaining > (size_t)OTA_WRITE_CHUNK) {
        return (size_t)OTA_WRITE_CHUNK;
    }
    return remaining;
}

bool ota_quiet_audio_allowed(const ota_quiet_t *q)
{
    return q == NULL || q->phase != OTA_QUIET_HELD;
}
