#include "face_ux.h"

#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "ambient_light_esp.h"
#include "audio_pipeline.h"
#include "groky.h"
#include "earcon.h"
#include "face_gesture.h"
#include "face_player.h"
#include "face_rim.h"
#include "face_theme.h"
#include "face_vec_view.h"
#include "moods.h"
#include "groky_alerts.h"
#include "ota_quiet.h"
#include "ota_update.h"
#include "ota_view.h"
#include "rim_clock.h"
#include "settings_ui.h"
#include "state_machine.h"
#include "ux_dimmer.h"
#include "ux_prefs.h"
#include "voice_client.h"

static const char *TAG = "face_ux";

#define RING_REPEAT_MS 3000

static ux_dimmer_t s_dim;
static int s_bright_set = -1;
static int64_t s_last_ms;
static bool s_sleepy;
static int s_state;
static int64_t s_ring_chime_ms;
static bool s_was_ringing;
static int s_ota_last = -1;
static int s_ota_shown = -1;
static bool s_ota_bg;
static lv_obj_t *s_screen;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static uint32_t accent_rgb(void)
{
    if (face_player_fullscreen()) {
        return face_theme_background(face_player_theme_light());
    }
    int idx = face_color_index(face_player_color());
    return face_color_rgb(idx >= 0 ? idx : FACE_COLOR_COUNT - 1);
}

void face_ux_start(void)
{
    ux_prefs_load();
    const ux_prefs_t *p = ux_prefs();
    if (ux_prefs_have_volume()) {
        /* Before the codec opens: the pipeline opens at this level. */
        audio_pipeline_set_volume(p->volume);
    }
    if (p->dnd) {
        /* Muted at boot: the wake word cannot fire and nothing is sent. */
        audio_pipeline_set_mic_muted(true);
    }
    ux_dimmer_init(&s_dim, p->brightness, p->auto_dim, p->quiet_start_h, p->quiet_end_h);
    earcon_start();
    /* Saved alarms and timers. */
    groky_alerts_start();
}

void face_ux_init(lv_obj_t *screen)
{
    s_screen = screen;
    face_rim_init(screen);
    s_last_ms = now_ms();
    ux_dimmer_touch(&s_dim, s_last_ms);
}

void face_ux_touch(void)
{
    ux_dimmer_touch(&s_dim, now_ms());
}

bool face_ux_dnd(void)
{
    return ux_prefs()->dnd;
}

void face_ux_set_dnd(bool on, const char *why)
{
    if (on == ux_prefs()->dnd && on == audio_pipeline_is_mic_muted()) {
        return;
    }
    ESP_LOGI(TAG, "%s by %s", on ? "dnd on, mic muted" : "dnd off, mic open", why != NULL ? why : "?");
    audio_pipeline_set_mic_muted(on);
    ux_prefs_set_dnd(on);
    earcon_post(on ? EARCON_FALL : EARCON_RISE);
    if (!on) {
        face_ux_touch();
    }
}

void face_ux_volume(int volume, bool tick)
{
    audio_pipeline_set_volume(volume);
    if (tick) {
        earcon_post(EARCON_TICK);
    }
}

void face_ux_volume_done(int volume)
{
    audio_pipeline_set_volume(volume);
    ux_prefs_set_volume(volume);
    ESP_LOGI(TAG, "volume %d saved", volume);
}

int face_ux_volume_now(void)
{
    return audio_pipeline_get_volume();
}

void face_ux_set_brightness(int pct, bool save)
{
    ux_dimmer_set_level(&s_dim, pct);
    face_ux_touch();
    if (save) {
        ux_prefs_set_brightness(pct);
    }
}

void face_ux_set_auto_dim(bool on, int quiet_start_h, int quiet_end_h)
{
    ux_prefs_set_auto_dim(on);
    ux_prefs_set_quiet_hours(quiet_start_h, quiet_end_h);
    s_dim.auto_dim = on;
    s_dim.quiet_start_h = ux_prefs()->quiet_start_h;
    s_dim.quiet_end_h = ux_prefs()->quiet_end_h;
    face_ux_touch();
}

bool face_ux_reduced_motion(void)
{
    return ux_prefs()->reduced_motion;
}

/* The sleepy pose belongs to an idle Groky only: DND or night dim. */
static bool want_sleepy(int state, bool night)
{
    return state == GROKY_STATE_IDLE && (ux_prefs()->dnd || night);
}

static void apply_sleepy(bool sleepy, bool repose)
{
    if (sleepy == s_sleepy) {
        return;
    }
    s_sleepy = sleepy;
    moods_set_asleep(sleepy);
    ESP_LOGI(TAG, "face %s", sleepy ? "sleepy (dim/dnd)" : "awake");
    if (repose) {
        face_player_set_app_state((groky_state_t)s_state);
    }
}

void face_ux_pre_state(int state)
{
    s_state = state;
    if (state != GROKY_STATE_IDLE) {
        /* Listening, thinking, speaking and error keep their own faces;
         * the player is about to show the new state, so no re-pose. */
        apply_sleepy(false, false);
    }
}

/* Light in the room, or UX_AMB_NO_LIGHT to leave the backlight alone. The
 * shell's sensor dot only lets a known share of the light through. */
static int32_t room_lux_x10(void)
{
    ambient_light_t light;
    if (!ux_prefs()->auto_bright) {
        return UX_AMB_NO_LIGHT;
    }
    ambient_light_get(&light);
    if (light.state != AMBIENT_LIGHT_OK) {
        return UX_AMB_NO_LIGHT;
    }
    return (int32_t)((int64_t)light.lux_x10 * CONFIG_GROKY_AMBIENT_LIGHT_WINDOW_X10 / 10);
}

static void tick_backlight(const face_ux_ctx_t *ctx, int64_t now, int minute)
{
    int dt = (int)(now - s_last_ms);
    s_last_ms = now;
    if (settings_ui_is_open()) {
        /* Menus stay readable while they are open. */
        ux_dimmer_touch(&s_dim, now);
    }
    ux_dimmer_room(&s_dim, room_lux_x10(), dt);
    int target = ux_dimmer_target(&s_dim, now, minute, ctx->clock_valid, ctx->show_night, ux_prefs()->dnd);
    int pct = ux_dimmer_step(&s_dim, target, dt);
    if (pct != s_bright_set) {
        s_bright_set = pct;
        bsp_display_brightness_set(pct);
    }
}

static void tick_ringing(const face_ux_ctx_t *ctx, int64_t now, bool alarm)
{
    if (!ctx->ringing) {
        s_was_ringing = false;
        return;
    }
    if (!s_was_ringing) {
        /* face.c played the first chime when the timer fired. */
        s_was_ringing = true;
        s_ring_chime_ms = now;
        face_ux_touch();
        return;
    }
    /* A night-time timer chimes once; an alarm is meant to wake. */
    if (now - s_ring_chime_ms >= RING_REPEAT_MS && (!ctx->show_night || alarm)) {
        s_ring_chime_ms = now;
        earcon_post(EARCON_TIMER);
    }
}

void face_ux_tick(const face_ux_ctx_t *ctx)
{
    int64_t now = now_ms();
    int minute = ctx->clock_valid ? (ctx->clock_seconds / 60) : -1;
    s_state = ctx->voice_state;
    groky_alerts_view_t alerts;
    groky_alerts_tick(ctx->voice_state, &alerts);
    face_ux_ctx_t merged = *ctx;
    merged.ringing = ctx->ringing || alerts.alarm_ringing;
    ctx = &merged;
    int ota = ota_update_progress();
    ota_view_t ota_view;
    bool night = false;
    ota_view_from_progress(ota, &ota_view);
    if (!ota_view_holds_screen(ota, ota_update_busy())) {
        night = ux_dimmer_night(&s_dim, now, minute, ctx->clock_valid, ctx->show_night);
        tick_backlight(ctx, now, minute);
        apply_sleepy(want_sleepy(ctx->voice_state, night), true);
        tick_ringing(ctx, now, alerts.alarm_ringing);
    }
    if (!ota_view_holds_screen(ota, ota_update_busy()) && s_ota_bg) {
        face_player_apply_theme();
        face_vec_view_show(true);
        face_player_set_app_state((groky_state_t)ctx->voice_state);
        s_ota_bg = false;
        s_ota_shown = -1;
    }
    s_ota_last = ota;
    if (ota_view_holds_screen(ota, ota_update_busy())) {
        if (s_ota_shown < 0) {
            face_vec_view_show(false);
        }
        if (s_screen != NULL && !s_ota_bg) {
            lv_obj_set_style_bg_color(s_screen, lv_color_hex(OTA_VIEW_BG_RGB), 0);
            lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
            s_ota_bg = true;
        }
        if (!ota_view_freeze_redraw(ota_update_flashing())) {
            int next = ota_view.ring_permille >= 0 ? ota_view.ring_permille : 0;
            s_ota_shown = ota_quiet_shown_progress(next, s_ota_shown);
            face_rim_view_t view = {0};
            view.now_ms = now;
            view.ota_permille = s_ota_shown;
            view.clock_mode = RIM_CLOCK_HIDDEN;
            face_rim_paint(&view);
        }
        return;
    }

    face_rim_view_t view = {0};
    view.now_ms = now;
    view.accent_rgb = accent_rgb();
    view.reduced_motion = ux_prefs()->reduced_motion;
    view.volume = audio_pipeline_get_volume();
    view.volume_alpha = ctx->volume_alpha;
    view.hold_permille = ctx->hold_permille;
    bool working = ctx->voice_state == GROKY_STATE_THINKING ||
                   (ctx->voice_state == GROKY_STATE_IDLE && voice_client_awaiting_answer());
    face_vec_view_set_followup(state_machine_followup());
    view.ringing = ctx->ringing;
    view.ota_permille = ota_view.ring_permille;
    bool idle = ctx->voice_state == GROKY_STATE_IDLE && !ctx->ringing && ota < 0 && !working;
    view.clock_mode = rim_clock_mode(ux_prefs()->clock_mode, ctx->clock_valid,
                                     idle && (ctx->idle_quiet || night), night);
    if (view.clock_mode != RIM_CLOCK_HIDDEN) {
        rim_clock_split(ctx->clock_seconds, &view.hour, &view.minute, &view.second);
    }
    face_rim_paint(&view);
}
