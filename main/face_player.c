#include "face_player.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "esp_log.h"
#include "nvs.h"

#include "groky.h"
#include "face_dots.h"
#include "face_gesture.h"
#include "face_ready.h"
#include "face_theme.h"
#include "face_vec_shape.h"
#include "face_vec_view.h"
#include "moods.h"

/* Vector face only */
/* The face is always the polar vector face (face_vec_view.c): nothing here
 * reads storage, decompresses frames or allocates internal DMA RAM. All
 * 25 canonical shapes (FVS_SHAPE_COUNT) are always selectable. A saved
 * groky_ux/face_eng is ignored. */

static const char *TAG = "face";

#define NVS_NS "groky_face"

typedef struct {
    const char *name;
    uint32_t rgb;
} face_color_t;

static const face_color_t k_colors[] = {
    {"white", 0xFFFFFF}, {"brown", 0x97683D}, {"red", 0xEA4045},
    {"orange", 0xED712E}, {"yellow", 0xF19D38}, {"green", 0x5BC67A},
    {"cyan", 0x54B9A6},  {"blue", 0x3C82F6},   {"violet", 0x885CF5},
    {"magenta", 0xEB4699},
};

static bool s_light;
static int s_color;
static int s_shape;
static int s_body_shape;
static uint32_t s_bg = FACE_BG_BLACK;
static char s_goal[24] = "idle";

/* Working dots. The view gets the working flag, but the face does not draw
 * dots or shrink for it; the
 * face itself always shows the app state.
 * face_dots (fed by the voice events) says when Groky is working: the
 * model is thinking, a Grok Bot ask is pending, or the gap after the
 * "checking" line while that ask waits for /speak. */
static groky_state_t s_app_state = GROKY_STATE_IDLE;
static bool s_dots_on;

/* Bots, notifications, alarms, output */
/* A named bot's look is on for its reply: nothing is saved, and the
 * user's own colour and shape come back when it ends. */
static bool s_look_hold;
static char s_look_color[16];
static char s_look_shape[16];

/* Dim and gray until Wi-Fi and the link are both up (face_ready.c).
 * Zero-initialised: boot starts gray. */
static face_ready_t s_online;

/* The user's colour on the current theme. */
static uint32_t look_rgb(void)
{
    return face_theme_bot_rgb(s_light, s_color, k_colors[s_color].rgb);
}

/* The colour on the glass: the look once online (unchanged, mix full),
 * the offline gray before, and a short eased blend between them. */
static uint32_t color_rgb(void)
{
    return face_ready_rgb(look_rgb(), s_bg, face_ready_mix(&s_online));
}

static void apply_theme_color(void)
{
    lv_obj_t *scr = lv_screen_active();
    if (scr != NULL) {
        lv_obj_set_style_bg_color(scr, lv_color_hex(s_bg), 0);
        lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    }
    face_vec_view_set_backdrop(s_bg);
    face_vec_view_set_color(color_rgb());
}

/* Any saved canonical shape (0..FVS_SHAPE_COUNT-1) is restored as is: no
 * pack decides which shapes exist. */
static int shape_from_name(const char *name)
{
    int idx = face_shape_index(name);
    if (idx == FACE_SHAPE_FULLSCREEN && FACE_SHAPE_FULLSCREEN == FVS_SHAPE_FULL) {
        return FVS_SHAPE_FULL;
    }
    return (idx >= 0 && idx < FVS_SHAPE_COUNT) ? idx : -1;
}

static void load_prefs(void)
{
    s_color = 0;
    s_shape = 0;
    s_body_shape = 0;
    s_light = false;
    nvs_handle_t handle;
    if (nvs_open(NVS_NS, NVS_READONLY, &handle) == ESP_OK) {
        char name[16];
        size_t n = sizeof(name);
        if (nvs_get_str(handle, "color", name, &n) == ESP_OK) {
            for (int i = 0; i < (int)(sizeof(k_colors) / sizeof(k_colors[0])); i++) {
                if (strcmp(k_colors[i].name, name) == 0) {
                    s_color = i;
                    break;
                }
            }
        }
        char sname[24];
        size_t sn = sizeof(sname);
        if (nvs_get_str(handle, "shape", sname, &sn) == ESP_OK) {
            int idx = shape_from_name(sname);
            if (idx >= 0) {
                s_shape = idx;
                s_body_shape = idx == FVS_SHAPE_FULL ? 0 : idx;
            }
        }
        uint8_t light = 0;
        if (nvs_get_u8(handle, "theme", &light) == ESP_OK) {
            s_light = light != 0;
        }
        nvs_close(handle);
    }
    s_bg = face_theme_background(s_light);
    ESP_LOGI(TAG, "loaded theme %s color %s shape %s",
             s_light ? "light" : "dark", k_colors[s_color].name, face_shape_name(s_shape));
}

static void save_prefs(void)
{
    nvs_handle_t handle;
    if (s_look_hold) {
        return;
    }
    if (nvs_open(NVS_NS, NVS_READWRITE, &handle) != ESP_OK) {
        return;
    }
    nvs_set_str(handle, "color", k_colors[s_color].name);
    nvs_set_str(handle, "shape", face_player_shape());
    nvs_set_u8(handle, "theme", s_light ? 1 : 0);
    nvs_commit(handle);
    nvs_close(handle);
}

static void set_goal(const char *name)
{
    snprintf(s_goal, sizeof(s_goal), "%s", name != NULL ? name : "none");
}

void face_player_attach(lv_obj_t *screen)
{
    load_prefs();
    lv_obj_set_style_bg_color(screen, lv_color_hex(s_bg), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    /* The first frame is rasterized before this returns: no pack, no wait. */
    face_vec_view_attach(screen, s_shape, color_rgb(), true);
    apply_theme_color();
    ESP_LOGI(TAG, "vector face, shape %s (%d shapes)", face_shape_name(s_shape), FVS_SHAPE_COUNT);
}

/* Working flag on whenever Groky is working: thinking, or face_dots
 * says so (a Grok Bot answer on its way, also under the listening face
 * while the person keeps talking). Never asleep, never over an error, and
 * not while a reply speaks (face_dots: audio wins). */
static bool dots_wanted(void)
{
    if (moods_asleep() || s_app_state == GROKY_STATE_ERROR) {
        return false;
    }
    if (s_app_state == GROKY_STATE_THINKING) {
        return true;
    }
    if (s_app_state == GROKY_STATE_SPEAKING) {
        return false;
    }
    return face_dots_view_now() == FACE_DOTS_ON;
}

static void show_app_state(void)
{
    bool asleep = moods_asleep();
    s_dots_on = dots_wanted();
    face_vec_view_set_state(s_app_state, asleep);
    face_vec_view_set_working(s_dots_on);
    set_goal(asleep ? "sleepy" : groky_state_name(s_app_state));
}

void face_player_set_app_state(groky_state_t state)
{
    s_app_state = state;
    if (state == GROKY_STATE_LISTENING) {
        face_dots_post(FACE_DOTS_EV_LISTENING);
    } else if (state == GROKY_STATE_ERROR) {
        face_dots_post(FACE_DOTS_EV_CANCEL);
    }
    show_app_state();
}

bool face_player_set_sequence(const char *name)
{
    if (name == NULL) {
        return false;
    }
    /* The rig takes mood and clip names ("done_b", "expr_sleepy", "blink"). */
    bool vec = face_vec_view_set_sequence(name);
    static const struct {
        const char *name;
        groky_state_t state;
    } k_states[] = {
        {"idle", GROKY_STATE_IDLE},           {"listening", GROKY_STATE_LISTENING},
        {"thinking", GROKY_STATE_THINKING},   {"speaking", GROKY_STATE_SPEAKING},
        {"streaming", GROKY_STATE_SPEAKING},  {"error", GROKY_STATE_ERROR},
    };
    for (int i = 0; i < (int)(sizeof(k_states) / sizeof(k_states[0])); i++) {
        if (strcasecmp(name, k_states[i].name) == 0) {
            face_player_set_app_state(k_states[i].state);
            return true;
        }
    }
    if (vec) {
        set_goal(name);
    }
    return vec;
}

void face_player_apply_theme(void)
{
    apply_theme_color();
    ESP_LOGI(TAG, "applied theme %s color %s bg %06x",
             s_light ? "light" : "dark", k_colors[s_color].name, (unsigned)s_bg);
}

bool face_player_set_color(const char *name)
{
    if (name == NULL) {
        return false;
    }
    for (int i = 0; i < (int)(sizeof(k_colors) / sizeof(k_colors[0])); i++) {
        if (strcmp(k_colors[i].name, name) == 0) {
            s_color = i;
            ESP_LOGI(TAG, "color %s", k_colors[s_color].name);
            face_player_apply_theme();
            save_prefs();
            return true;
        }
    }
    return false;
}

bool face_player_set_shape(const char *name)
{
    /* Every canonical shape, as a 280 ms polar morph. */
    int idx = shape_from_name(name);
    if (idx < 0) {
        return false;
    }
    if (idx != FVS_SHAPE_FULL) {
        s_body_shape = idx;
    }
    if (s_shape != idx) {
        s_shape = idx;
        ESP_LOGI(TAG, "shape %s (vector morph)", face_shape_name(s_shape));
        save_prefs();
    }
    face_vec_view_set_shape(idx, true);
    return true;
}

bool face_player_fullscreen(void)
{
    return s_shape == FVS_SHAPE_FULL;
}

bool face_player_set_fullscreen(bool on)
{
    if (on) {
        return face_player_set_shape(FACE_SHAPE_FULLSCREEN_NAME);
    }
    return face_player_set_shape(face_shape_name(s_body_shape));
}

void face_player_touch(int x, int y)
{
    face_vec_view_touch(x, y);
}

const char *face_player_shape(void)
{
    return face_shape_name(s_shape);
}

int face_player_shape_count(void)
{
    return FVS_SHAPE_COUNT;
}

bool face_player_has_shape(int canon_index)
{
    return canon_index >= 0 && canon_index < FVS_SHAPE_COUNT;
}

void face_player_set_theme(bool light)
{
    s_light = light;
    s_bg = face_theme_background(light);
    ESP_LOGI(TAG, "theme %s", light ? "light" : "dark");
    face_player_apply_theme();
    save_prefs();
}

void face_player_pop(void)
{
    face_vec_view_pop();
}

void face_player_set_link_ready(bool wifi_connected, bool link_up, int64_t now_ms)
{
    bool was = face_ready_is_online(&s_online);
    if (face_ready_step(&s_online, wifi_connected, link_up, now_ms)) {
        face_vec_view_set_color(color_rgb());
    }
    if (face_ready_is_online(&s_online) != was) {
        ESP_LOGI(TAG, "face %s (wifi %d link %d)", was ? "dims, offline" : "brightens, online",
                 wifi_connected, link_up);
    }
}

void face_player_tick(void)
{
    /* Working started or ended without a state change: for example the
     * "checking" line finished and Groky waits for /speak. */
    if (dots_wanted() != s_dots_on) {
        ESP_LOGI(TAG, "working dots %s", s_dots_on ? "off" : "on");
        show_app_state();
    }
    face_vec_view_tick();
}

void face_player_stats(int *decode_ms, int *blit_ms, int *fps)
{
    int render_ms = 0;
    int vfps = 0;
    face_vec_view_stats(&render_ms, &vfps);
    if (decode_ms) {
        *decode_ms = 0; /* no frames to decode */
    }
    if (blit_ms) {
        *blit_ms = render_ms;
    }
    if (fps) {
        *fps = vfps;
    }
}

const char *face_player_sequence(void)
{
    return s_goal;
}

const char *face_player_color(void)
{
    return k_colors[s_color].name;
}

bool face_player_theme_light(void)
{
    return s_light;
}

void face_player_look_override(const char *color, const char *shape)
{
    if (!s_look_hold) {
        snprintf(s_look_color, sizeof(s_look_color), "%s", face_player_color());
        snprintf(s_look_shape, sizeof(s_look_shape), "%s", face_player_shape());
        s_look_hold = true;
    }
    if (color != NULL) {
        (void)face_player_set_color(color);
    }
    if (shape != NULL) {
        (void)face_player_set_shape(shape);
    }
}

void face_player_look_restore(void)
{
    if (!s_look_hold) {
        return;
    }
    (void)face_player_set_color(s_look_color);
    (void)face_player_set_shape(s_look_shape);
    s_look_hold = false;
}
