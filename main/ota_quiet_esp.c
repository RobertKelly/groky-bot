#include "ota_quiet.h"

#include "audio_pipeline.h"
#include "sounds.h"

static ota_quiet_t s_quiet;
static int s_bound;

static void io_play_updating(void)
{
    sounds_play("updating");
}

static void io_wait_playback(void)
{
    audio_pipeline_wait_idle(OTA_SOUND_WAIT_MS);
}

static void io_stop_audio(void)
{
    audio_pipeline_ota_hold();
}

static void io_flush_i2s(void)
{
    audio_pipeline_flush_i2s();
}

static void io_set_amp(int level)
{
    audio_pipeline_set_amp(level);
}

static void io_pause_heavy(int paused)
{
    audio_pipeline_ota_park(paused);
}

static void io_restore_audio(void)
{
    audio_pipeline_ota_release();
}

static void bind_once(void)
{
    ota_quiet_io_t io;
    if (s_bound) {
        return;
    }
    io.play_updating = io_play_updating;
    io.wait_playback = io_wait_playback;
    io.stop_audio = io_stop_audio;
    io.flush_i2s = io_flush_i2s;
    io.set_amp = io_set_amp;
    io.pause_heavy = io_pause_heavy;
    io.restore_audio = io_restore_audio;
    ota_quiet_bind(&io);
    ota_quiet_init(&s_quiet);
    s_bound = 1;
}

void ota_quiet_hw_begin(void)
{
    bind_once();
    ota_quiet_begin(&s_quiet);
}

void ota_quiet_hw_abort(void)
{
    bind_once();
    ota_quiet_abort(&s_quiet);
}

bool ota_quiet_hw_held(void)
{
    return s_bound && ota_quiet_held(&s_quiet);
}
