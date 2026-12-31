#include "cpu_watch_esp.h"
#include "face.h"
#include "settings_ui.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "lvgl.h"
#include "sdkconfig.h"

#include "audio_pipeline.h"
#include "groky.h"
#include "bsp/esp-bsp.h"
#include "event_bus.h"
#include "face_gesture.h"
#include "face_player.h"
#include "face_theme.h"
#include "earcon.h"
#include "face_ux.h"
#include "groky_alerts.h"
#include "ota_update.h"
#include "touch_gesture.h"
#include "timer_arc.h"
#include "ui_eyes.h"
#include "groky_panel.h"
#include "sounds.h"
#include "voice_client.h"
#include "voice_turn.h"
#include "wake_hist.h"
#include "bot_registry.h"
#include "bot_store.h"

static const char *TAG = "face";
/* Face UX */

#define MAX_TIMERS 4

typedef struct {
    char id[40];
    char label[48];
    int seconds;
    int64_t started_at;
    int64_t local_start_us;
    bool use_mono;
    bool from_local;
    bool on;
    bool fired;
} timer_slot_t;

typedef enum {
    CMD_SHOW = 1,
} cmd_kind_t;

typedef struct {
    cmd_kind_t kind;
    char *json;
} face_cmd_t;

static QueueHandle_t s_cmds;
static timer_slot_t s_timers[MAX_TIMERS];
static bool s_night;
static bool s_mic_muted;
static int s_clock_h = -1;
static int s_clock_m;
static int s_clock_s;
static int64_t s_clock_us;
/* Set by face_clock_resync() when the time zone changes; the clock reads
 * localtime_r again on the next paint (docs/TIMEZONE.md). */
static atomic_bool s_clock_resync;
static int s_voice_state;
static int64_t s_active_us;
static int s_flash;
static atomic_bool s_link_up;
static atomic_uint s_timer_view;
static int s_local_n;

static lv_obj_t *s_arcs[MAX_TIMERS];
static lv_obj_t *s_flash_box;
static bool s_ui;

static bool g_down;
static bool g_picker_touch;
static int g_x0, g_y0, g_x, g_y;
static int64_t g_down_us;
static bool g_long;
static bool g_cancel_press;
/* Gestures (touch_gesture.c): volume rim, two-finger settings
 * hold, double tap DND. Idle talk waits out the double-tap window;
 * stop and cancel act on release and keep that window open. */
static touch_gesture_t s_tg;
static bool s_tg_ready;
static int s_hold_permille = -1;
static int64_t s_ring_us;
static int64_t s_tap_guard_us;
static face_look_t s_look;
static face_swipe_t s_lv_swipe;

static int shape_ok_cb(int index, void *ctx)
{
    (void)ctx;
    return face_player_has_shape(index) ? 1 : 0;
}

static void apply_swipe_look(face_swipe_t swipe)
{
    s_look.shape_count = face_player_shape_count();
    face_change_t change = face_look_apply(&s_look, swipe, shape_ok_cb, NULL);
    if (change == FACE_CHANGE_COLOR) {
        face_player_set_color(face_color_name(s_look.color));
    } else if (change == FACE_CHANGE_SHAPE) {
        face_player_set_shape(face_shape_name(s_look.shape));
    }
}

static void face_gesture_cb(lv_event_t *event)
{
    lv_indev_t *indev = lv_indev_active();
    lv_dir_t dir;
    (void)event;
    if (indev == NULL) {
        return;
    }
    dir = lv_indev_get_gesture_dir(indev);
    if (g_down && bot_picker_in_top_band(g_y0)) {
        return;
    }
    if (dir == LV_DIR_LEFT) {
        s_lv_swipe = FACE_SWIPE_LEFT;
    } else if (dir == LV_DIR_RIGHT) {
        s_lv_swipe = FACE_SWIPE_RIGHT;
    } else if (dir == LV_DIR_TOP) {
        s_lv_swipe = FACE_SWIPE_UP;
    } else if (dir == LV_DIR_BOTTOM) {
        s_lv_swipe = FACE_SWIPE_DOWN;
    }
}

static void scopy(char *dst, size_t n, const char *src)
{
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, n, "%s", src);
}

static const char *jstr(const cJSON *root, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsString(item) || item->valuestring == NULL) {
        return "";
    }
    return item->valuestring;
}

static void queue_cmd(face_cmd_t *cmd)
{
    if (s_cmds == NULL || xQueueSend(s_cmds, &cmd, 0) != pdTRUE) {
        free(cmd->json);
        free(cmd);
    }
}

static void note_activity(void)
{
    s_active_us = esp_timer_get_time();
    face_ux_touch();
}

static void toggle_mic(const char *why)
{
    bool muted = !face_ux_dnd();
    face_ux_set_dnd(muted, why);
    s_mic_muted = audio_pipeline_is_mic_muted();
    if (!muted) {
        note_activity();
    }
}

static void chime(void)
{
    /* Never on the LVGL task: a sound write can wait seconds for ring
     * space. The earcon task plays it, and never into an open mic. */
    earcon_post(EARCON_TIMER);
}

static void clear_id(const char *id)
{
    if (id == NULL || id[0] == '\0') {
        return;
    }
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (s_timers[i].on && strcmp(s_timers[i].id, id) == 0) {
            s_timers[i].on = false;
            groky_alerts_timer_cleared(id);
        }
    }
}

static int timer_index(const char *id, bool create)
{
    int free_slot = -1;
    int64_t oldest = INT64_MAX;
    int oldest_i = 0;
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (s_timers[i].on && strcmp(s_timers[i].id, id) == 0) {
            return i;
        }
        if (!s_timers[i].on && free_slot < 0) {
            free_slot = i;
        }
        if (s_timers[i].on && s_timers[i].started_at < oldest) {
            oldest = s_timers[i].started_at;
            oldest_i = i;
        }
    }
    if (!create) {
        return -1;
    }
    return free_slot >= 0 ? free_slot : oldest_i;
}

static void apply_idle_obj(const cJSON *root);

static void apply_show(const cJSON *root)
{
    const char *type = jstr(root, "type");
    const char *id = jstr(root, "id");
    if (strcmp(type, "clear") == 0) {
        clear_id(id);
        return;
    }
    if (strcmp(type, "timer") == 0) {
        const cJSON *seconds_field = cJSON_GetObjectItemCaseSensitive(root, "seconds");
        int seconds = cJSON_IsNumber(seconds_field) ? seconds_field->valueint : 0;
        const char *label = jstr(root, "label");
        for (int i = 0; i < MAX_TIMERS; i++) {
            if (s_timers[i].on && s_timers[i].from_local && s_timers[i].seconds == seconds &&
                strcmp(s_timers[i].label, label) == 0) {
                s_timers[i].on = false;
                groky_alerts_timer_cleared(s_timers[i].id);
            }
        }
        int slot = timer_index(id, true);
        timer_slot_t *t = &s_timers[slot];
        memset(t, 0, sizeof(*t));
        scopy(t->id, sizeof(t->id), id);
        scopy(t->label, sizeof(t->label), jstr(root, "label"));
        const cJSON *started = cJSON_GetObjectItemCaseSensitive(root, "started_at");
        t->seconds = seconds;
        t->started_at = cJSON_IsNumber(started) ? (int64_t)started->valuedouble : 0;
        t->on = t->seconds > 0 && t->id[0] != '\0';
        if (t->on && t->started_at > 1700000000) {
            groky_alerts_timer_saved(t->id, t->started_at + t->seconds, t->seconds);
        }
        return;
    }
    if (strcmp(type, "idle") == 0) {
        apply_idle_obj(root);
    }
}

static void apply_idle_obj(const cJSON *root)
{
    const char *time = jstr(root, "time");
    int y = 0, mo = 0, d = 0, h = 0, m = 0, s = 0;
    if (sscanf(time, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &m, &s) >= 5) {
        s_clock_h = h;
        s_clock_m = m;
        s_clock_s = s;
        s_clock_us = esp_timer_get_time();
    }
    (void)y;
    (void)mo;
    (void)d;
    const cJSON *night = cJSON_GetObjectItemCaseSensitive(root, "night");
    s_night = cJSON_IsBool(night) && cJSON_IsTrue(night);
}

static void paint_overlays(void)
{
    if (!s_ui) {
        return;
    }
    int64_t now = (int64_t)time(NULL);
    for (int i = 0; i < MAX_TIMERS; i++) {
        timer_slot_t *t = &s_timers[i];
        if (s_arcs[i] == NULL) {
            continue;
        }
        if (!timer_arc_visible(t->on, t->seconds, t->fired)) {
            /* Hidden once off, and once fired: the finished timer's dark
             * track would be redrawn with masks on every face frame while
             * it rings (see timer_arc.h). */
            lv_obj_add_flag(s_arcs[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        int64_t elapsed = 0;
        if (t->use_mono) {
            elapsed = (esp_timer_get_time() - t->local_start_us) / 1000000LL;
        } else if (t->started_at > 0) {
            elapsed = now - t->started_at;
        }
        if (elapsed < 0) {
            elapsed = 0;
        }
        int remain = t->seconds - (int)elapsed;
        if (remain < 0) {
            remain = 0;
        }
        int value = (remain * 1000) / t->seconds;
        lv_obj_remove_flag(s_arcs[i], LV_OBJ_FLAG_HIDDEN);
        lv_arc_set_value(s_arcs[i], value);
        if (remain == 0 && !t->fired) {
            t->fired = true;
            s_ring_us = esp_timer_get_time();
            s_flash = 8;
            if (!s_night) {
                chime();
            }
        }
    }
    if (atomic_exchange(&s_clock_resync, false)) {
        s_clock_h = -1;
    }
    if (s_clock_h < 0) {
        time_t wall = time(NULL);
        struct tm parts;
        if (wall > 1700000000 && localtime_r(&wall, &parts) != NULL) {
            s_clock_h = parts.tm_hour;
            s_clock_m = parts.tm_min;
            s_clock_s = parts.tm_sec;
            s_clock_us = esp_timer_get_time();
        }
    }
    /* Backlight: face_ux_tick() owns it (ux_dimmer: level, Auto-Dim, DND). */
    if (s_flash_box != NULL) {
        if (s_flash > 0) {
            lv_obj_remove_flag(s_flash_box, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_opa(s_flash_box, (lv_opa_t)(s_flash * 28), 0);
            s_flash--;
        } else {
            lv_obj_add_flag(s_flash_box, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void start_timer_seconds(int seconds, const char *label)
{
    char id[24];
    snprintf(id, sizeof(id), "local-%d", ++s_local_n);
    int slot = timer_index(id, true);
    timer_slot_t *timer = &s_timers[slot];
    memset(timer, 0, sizeof(*timer));
    scopy(timer->id, sizeof(timer->id), id);
    scopy(timer->label, sizeof(timer->label), label);
    timer->seconds = seconds;
    timer->from_local = true;
    timer->local_start_us = esp_timer_get_time();
    time_t wall = time(NULL);
    if (wall > 1700000000) {
        timer->started_at = (int64_t)wall;
    } else {
        timer->use_mono = true;
    }
    timer->on = true;
    if (!timer->use_mono) {
        groky_alerts_timer_saved(timer->id, timer->started_at + seconds, seconds);
    }
}

void face_start_minutes(int minutes)
{
    if (minutes < 1) {
        minutes = 1;
    }
    if (minutes > 180) {
        minutes = 180;
    }
    start_timer_seconds(minutes * 60, "Timer");
}

void face_cancel_timers(void)
{
    groky_alerts_timers_cleared();
    for (int i = 0; i < MAX_TIMERS; i++) {
        s_timers[i].on = false;
    }
}

void face_clock_resync(void)
{
    atomic_store(&s_clock_resync, true);
}

static bool timers_ringing(void)
{
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (s_timers[i].on && s_timers[i].fired) {
            return true;
        }
    }
    return false;
}

/* Silence and clear every ringing timer. Taps in the next second are
 * swallowed, so a double tap on a ringing timer never starts listening. */
static void stop_ringing(const char *why)
{
    for (int i = 0; i < MAX_TIMERS; i++) {
        timer_slot_t *t = &s_timers[i];
        if (!t->on || !t->fired) {
            continue;
        }
        t->on = false;
        groky_alerts_timer_cleared(t->id);
    }
    s_ring_us = 0;
    s_tap_guard_us = esp_timer_get_time() + 1000000;
    ESP_LOGI(TAG, "timer ringing stopped by %s", why);
}

static tg_tap_t resolve_tap(void)
{
    tg_tap_ctx_t ctx = {
        .timer_ringing = timers_ringing(),
        .awaiting_answer = voice_client_awaiting_answer(),
        .phase = s_voice_state <= GROKY_STATE_SPEAKING ? s_voice_state : 0,
        .muted = s_mic_muted,
    };
    return tg_resolve_tap(&ctx);
}

static void stop_turn(const char *why)
{
    ESP_LOGI(TAG, "tap, %s", why);
    voice_client_cancel();
    event_bus_post(GROKY_EVT_LOCAL_DONE, 0, NULL);
}

static void handle_tap(void)
{
    tg_tap_t act = resolve_tap();
    if (act == TG_TAP_STOP_TIMER) {
        /* A ringing timer is silenced. The tap never starts listening. */
        stop_ringing("tap");
        return;
    }
    if (groky_alerts_tap(s_voice_state)) {
        /* Snooze a ringing alarm 9 min. Nothing is written on the face. */
        return;
    }
    if (act == TG_TAP_CANCEL_WAIT || act == TG_TAP_CANCEL_REPLY) {
        stop_turn(act == TG_TAP_CANCEL_WAIT ? "cancel the Grok Bot wait" : "cancel the reply");
        return;
    }
    if (act == TG_TAP_STOP_LISTEN) {
        stop_turn("end listening");
        return;
    }
    if (act == TG_TAP_MUTED) {
        /* Do Not Disturb: no listening. */
        return;
    }
    ESP_LOGI(TAG, "tap, start listening");
    wake_hist_add(WAKE_HIST_TAP, NULL, 0, 0, 0, 0);
    event_bus_post(GROKY_EVT_TALK, 0, NULL);
}

static void handle_double_tap(void)
{
    if (groky_alerts_double_tap(s_voice_state)) {
        /* Dismiss a ringing or snoozed alarm. */
        return;
    }
    tg_tap_ctx_t ctx = {
        .timer_ringing = timers_ringing(),
        .awaiting_answer = voice_client_awaiting_answer(),
        .phase = s_voice_state <= GROKY_STATE_SPEAKING ? s_voice_state : 0,
        .muted = s_mic_muted,
    };
    if (!face_ux_dnd() && tg_double_tap_stops_turn(&ctx)) {
        stop_turn("double tap stops the turn");
    }
    toggle_mic("double tap");
}

static void gesture_tick(bool down, int x, int y)
{
    if (settings_ui_is_open()) {
        s_hold_permille = -1;
        return;
    }
    int64_t now = esp_timer_get_time();
    if (!s_tg_ready) {
        tg_init(&s_tg, face_ux_volume_now());
        s_tg_ready = true;
    } else if (s_tg.mode == TG_MODE_NONE) {
        /* Voice or settings may have moved the level. */
        tg_set_volume(&s_tg, face_ux_volume_now());
    }
    /* touch_gesture.c decides volume, two-finger hold, tap, double tap and
     * swipe from the GT911 finger count. Nothing here blocks: sounds go
     * to the earcon task and state to the ui_eyes mailbox. */
    tg_out_t out = tg_step(&s_tg, down, x, y, down ? ui_eyes_touch_points() : 0, now / 1000);
    if ((out.flags & TG_F_HOLD_CUE) != 0) {
        s_hold_permille = out.hold_permille;
    }
    if ((out.flags & TG_F_HOLD_CANCEL) != 0) {
        s_hold_permille = -1;
    }
    if ((out.flags & TG_F_VOLUME_ENTER) != 0) {
        ESP_LOGI(TAG, "right rim hold, volume %d", out.volume);
        g_cancel_press = false;
        face_ux_touch();
    }
    if ((out.flags & TG_F_VOLUME_SET) != 0) {
        face_ux_volume(out.volume, (out.flags & TG_F_VOLUME_TICK) != 0);
    }
    if ((out.flags & TG_F_VOLUME_EXIT) != 0) {
        face_ux_volume_done(out.volume);
    }
    if ((out.flags & TG_F_SINGLE) != 0 && now >= s_tap_guard_us) {
        if (bot_picker_ui_open_now() || g_picker_touch) {
            if (bot_picker_ui_open_now()) {
                bot_picker_ui_tick(now / 1000, false, s_tg.tap_x, s_tg.tap_y, true, 0, 0, true);
            }
            g_picker_touch = false;
        } else {
            handle_tap();
        }
    }
    if (down && !g_down) {
        g_down = true;
        g_picker_touch = bot_picker_ui_open_now();
        g_x0 = g_x = x;
        g_y0 = g_y = y;
        g_down_us = now;
        g_long = false;
        g_cancel_press = false;
        note_activity();
        /* Remember that this press landed while speaking or thinking, but do
         * not cancel yet. A swipe to change colour or shape starts the same
         * way as a tap; only a release that is still a tap interrupts. */
        g_cancel_press = !groky_alerts_alarm_ringing() &&
                         voice_turn_on_tap((voice_phase_t)s_voice_state, true) == VOICE_ACT_CANCEL;
    } else if (down && g_down) {
        g_x = x;
        g_y = y;
        bool owned = (out.flags & TG_F_CONSUMED) != 0;
        /* Settings: two fingers held 0.9 s anywhere (rim fill while held),
         * or one finger held still for 2 s away from the volume rim. */
        bool still = !owned && !s_tg.moved && !s_tg.right_edge && s_tg.max_points < 2;
        if (!g_long && ((out.flags & TG_F_SETTINGS) != 0 || (still && (now - g_down_us) > 2000000))) {
            bool two = s_tg.max_points >= 2;
            g_long = true;
            g_cancel_press = false;
            s_hold_permille = -1;
            if (two || !groky_alerts_long_press()) {
                ESP_LOGI(TAG, "%s opens settings", two ? "two finger hold" : "long press");
                settings_ui_open();
            }
            g_down = false;
        }
    } else if (!down && g_down) {
        g_down = false;
        int dx = g_x - g_x0;
        int dy = g_y - g_y0;
        if (g_long || (out.flags & TG_F_CONSUMED) != 0) {
            /* Volume or a two-finger hold owned this touch: never a tap,
             * a swipe or an interrupt. */
            g_cancel_press = false;
            s_lv_swipe = FACE_SWIPE_NONE;
            return;
        }
        face_player_touch(g_x, g_y);
        face_swipe_t swipe = s_lv_swipe != FACE_SWIPE_NONE ? s_lv_swipe : face_swipe_from_delta(dx, dy);
        s_lv_swipe = FACE_SWIPE_NONE;
        if (bot_picker_ui_open_now() || g_picker_touch) {
            if (bot_picker_ui_open_now()) {
                bot_picker_ui_tick(now / 1000, false, g_x, g_y, true, dx, dy, face_swipe_is_tap(swipe));
            }
            g_picker_touch = false;
            tg_cancel_wait(&s_tg);
            g_cancel_press = false;
            return;
        }
        if (!face_swipe_is_tap(swipe)) {
            if (bot_picker_in_top_band(g_y0)) {
                if (bot_picker_top_swipe(g_y0, dx, dy)) {
                    bot_picker_ui_open();
                    g_picker_touch = true;
                }
                tg_cancel_wait(&s_tg);
                g_cancel_press = false;
                return;
            }
            apply_swipe_look(swipe);
            tg_cancel_wait(&s_tg);
            g_cancel_press = false;
            return;
        }
        bool tap = (out.flags & TG_F_TAP) != 0;
        if (tap && now < s_tap_guard_us) {
            /* Taps right after silencing a timer are not a new request. */
            tg_cancel_wait(&s_tg);
            g_cancel_press = false;
            return;
        }
        if ((out.flags & TG_F_DOUBLE) != 0) {
            g_cancel_press = false;
            handle_double_tap();
            return;
        }
        if (tap && groky_alerts_alarm_ringing()) {
            g_cancel_press = false;
        } else if (tap) {
            tg_tap_t act = resolve_tap();
            if (act == TG_TAP_STOP_TIMER) {
                tg_cancel_wait(&s_tg);
                g_cancel_press = false;
                stop_ringing("tap");
                return;
            }
            if (tg_tap_is_instant(act)) {
                g_cancel_press = true;
            }
        }
        if (g_cancel_press && !g_long) {
            g_cancel_press = false;
            tg_consume_single(&s_tg);
            tg_tap_t act = resolve_tap();
            if (act == TG_TAP_STOP_LISTEN) {
                stop_turn("end listening");
            } else if (act == TG_TAP_CANCEL_WAIT) {
                stop_turn("cancel the Grok Bot wait");
            } else {
                stop_turn("cancel");
            }
            return;
        }
        g_cancel_press = false;
        /* A first tap: touch_gesture.c reports TG_F_SINGLE after 350 ms
         * when no second tap comes, and handle_tap() runs then. */
    }
}

static lv_obj_t *make_arc(lv_obj_t *parent, int size, int width, uint32_t color)
{
    lv_obj_t *arc = lv_arc_create(parent);
    lv_obj_remove_style_all(arc);
    lv_obj_set_size(arc, size, size);
    lv_obj_center(arc);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_range(arc, 0, 1000);
    lv_arc_set_value(arc, 0);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(arc, width, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x242424), LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(color), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, 0);
    return arc;
}

void face_ui_init(void *screen)
{
    lv_obj_t *scr = (lv_obj_t *)screen;
    /* A circular clip on the square framebuffer anti-aliases into a 1px
     * white ring on the round glass, and leaves the bottom rows noisy.
     * The panel is already round. Keep the buffer square. Fill black
     * first; face_player_apply_theme() below restores a saved cream
     * background. Without that call a light theme stays black on black. */
    lv_obj_set_style_radius(scr, 0, 0);
    lv_obj_set_style_clip_corner(scr, false, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_set_style_outline_width(scr, 0, 0);
    lv_obj_set_style_shadow_width(scr, 0, 0);
    lv_obj_set_style_bg_color(scr, lv_color_hex(FACE_BG_BLACK), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    static const uint32_t colors[MAX_TIMERS] = {0x3DDCFF, 0xFFB020, 0x7AA2FF, 0xFF6B6B};
    for (int i = 0; i < MAX_TIMERS; i++) {
        s_arcs[i] = make_arc(scr, GROKY_PX(704), GROKY_PX(10), colors[i]);
        lv_obj_add_flag(s_arcs[i], LV_OBJ_FLAG_HIDDEN);
    }

    s_flash_box = lv_obj_create(scr);
    lv_obj_set_size(s_flash_box, BSP_LCD_H_RES, BSP_LCD_V_RES);
    lv_obj_set_style_bg_color(s_flash_box, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_width(s_flash_box, 0, 0);
    lv_obj_set_style_outline_width(s_flash_box, 0, 0);
    lv_obj_set_style_shadow_width(s_flash_box, 0, 0);
    lv_obj_set_style_radius(s_flash_box, 0, 0);
    lv_obj_remove_flag(s_flash_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_flash_box, LV_OBJ_FLAG_HIDDEN);

    s_active_us = esp_timer_get_time();
    s_ui = true;
    face_look_init(&s_look, face_player_shape_count());
    face_look_allow_fullscreen(&s_look, 1);
    face_look_load(&s_look, face_player_color(), face_player_shape());
    lv_obj_add_event_cb(scr, face_gesture_cb, LV_EVENT_GESTURE, NULL);
    face_player_apply_theme();
    face_ux_init(scr);
    bot_picker_ui_init(scr);
    ESP_LOGI(TAG, "face ready, touch is polled (TP_INT is not wired)");
    cpu_watch_start();
}

static void drain_cmds(void)
{
    face_cmd_t *cmd = NULL;
    while (s_cmds != NULL && xQueueReceive(s_cmds, &cmd, 0) == pdTRUE && cmd != NULL) {
        if (cmd->kind == CMD_SHOW && cmd->json != NULL) {
            cJSON *root = cJSON_Parse(cmd->json);
            const cJSON *ver = root == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(root, "v");
            if (root != NULL && cJSON_IsNumber(ver) && ver->valueint == 1) {
                apply_show(root);
            }
            cJSON_Delete(root);
        }
        free(cmd->json);
        free(cmd);
    }
}

/* Timers saved before a reboot come back once the wall clock is
 * set; one that ended during the reboot (within 10 min) still rings. */
static void restore_timers(void)
{
    char id[40];
    int64_t target = 0;
    int seconds = 0;
    while (groky_alerts_take_timer(id, sizeof(id), &target, &seconds)) {
        int slot = timer_index(id, true);
        timer_slot_t *t = &s_timers[slot];
        if (t->on && strcmp(t->id, id) == 0) {
            continue;
        }
        memset(t, 0, sizeof(*t));
        scopy(t->id, sizeof(t->id), id);
        scopy(t->label, sizeof(t->label), "Timer");
        t->seconds = seconds;
        t->started_at = target - seconds;
        t->from_local = strncmp(id, "local-", 6) == 0;
        t->on = true;
        if (t->from_local && atoi(id + 6) > s_local_n) {
            s_local_n = atoi(id + 6);
        }
        ESP_LOGI(TAG, "timer %s restored, %lld s left", id, (long long)(target - (int64_t)time(NULL)));
    }
}

/* Rim cues, dimmer, sleepy pose and rim clock (face_ux.c). */
static void ux_tick(void)
{
    int64_t now = esp_timer_get_time();
    restore_timers();
    bool ringing = timers_ringing();
    if (ringing && s_ring_us > 0 && now - s_ring_us > 60000000LL) {
        stop_ringing("timeout");
        ringing = false;
    }
    face_ux_ctx_t ctx = {0};
    ctx.voice_state = s_voice_state;
    ctx.ringing = ringing;
    ctx.show_night = s_night;
    if (s_clock_h >= 0) {
        int64_t add = (now - s_clock_us) / 1000000LL;
        int total = s_clock_h * 3600 + s_clock_m * 60 + s_clock_s + (int)add;
        ctx.clock_valid = true;
        ctx.clock_seconds = ((total % 86400) + 86400) % 86400;
    }
    ctx.idle_quiet = s_voice_state == 0 && (now - s_active_us) > 15000000LL;
    ctx.volume_alpha = s_tg_ready ? tg_volume_alpha(&s_tg, now / 1000) : 0;
    ctx.hold_permille = s_hold_permille;
    face_ux_tick(&ctx);
}

void face_ui_tick(void)
{
    drain_cmds();
    s_mic_muted = audio_pipeline_is_mic_muted();
    bool down = false;
    int x = 0;
    int y = 0;
    lv_indev_t *indev = bsp_display_get_input_dev();
    if (indev != NULL && lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) {
        lv_point_t point;
        lv_indev_get_point(indev, &point);
        down = true;
        x = point.x;
        y = point.y;
    }
    if (!ota_update_holds_screen()) {
        gesture_tick(down, x, y);
        bot_picker_ui_tick(esp_timer_get_time() / 1000, down, x, y, false, 0, 0, false);
        bot_face_ui_tick(s_voice_state);
        paint_overlays();
    } else {
        for (int i = 0; i < MAX_TIMERS; i++) {
            if (s_arcs[i] != NULL) {
                lv_obj_add_flag(s_arcs[i], LV_OBJ_FLAG_HIDDEN);
            }
        }
        if (s_flash_box != NULL) {
            lv_obj_add_flag(s_flash_box, LV_OBJ_FLAG_HIDDEN);
        }
    }
    /* audio loop stall split: publish the timer state for diagnostics. */
    {
        unsigned bits = 0;
        for (int i = 0; i < MAX_TIMERS; i++) {
            const timer_slot_t *t = &s_timers[i];
            if (timer_arc_visible(t->on, t->seconds, t->fired)) {
                bits |= 1u;
            }
            if (t->on && t->fired) {
                bits |= 2u;
            }
        }
        atomic_store(&s_timer_view, bits);
    }
    ux_tick();
}

void face_set_link(bool up)
{
    atomic_store(&s_link_up, up);
}

bool face_link_up(void)
{
    return atomic_load(&s_link_up);
}

void face_on_state(int state)
{
    s_voice_state = state;
    if (state != 0) {
        note_activity();
    }
}

static bool enqueue_json(cmd_kind_t kind, const char *json)
{
    if (s_cmds == NULL || json == NULL) {
        return false;
    }
    face_cmd_t *cmd = calloc(1, sizeof(*cmd));
    if (cmd == NULL) {
        return false;
    }
    cmd->kind = kind;
    cmd->json = strdup(json);
    if (cmd->json == NULL) {
        free(cmd);
        return false;
    }
    queue_cmd(cmd);
    return true;
}

bool face_submit_show(const char *json)
{
    if (json == NULL) {
        return false;
    }
    cJSON *root = cJSON_Parse(json);
    const cJSON *ver = root == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(root, "v");
    bool ok = root != NULL && cJSON_IsNumber(ver) && ver->valueint == 1 &&
              cJSON_IsString(cJSON_GetObjectItemCaseSensitive(root, "type"));
    cJSON_Delete(root);
    if (!ok) {
        return false;
    }
    return enqueue_json(CMD_SHOW, json);
}

void face_start(void)
{
    face_ux_start();
    s_cmds = xQueueCreate(12, sizeof(face_cmd_t *));
    s_active_us = esp_timer_get_time();
    if (s_cmds == NULL) {
        ESP_LOGE(TAG, "queue failed");
    }
}

/* audio loop stall split: bit 0 a countdown arc is showing, bit 1 a timer
 * is ringing. Updated by the LVGL task once per face tick. */
unsigned face_timer_view(void)
{
    return atomic_load(&s_timer_view);
}
