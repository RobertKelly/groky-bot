#include "ux_prefs.h"

#include "esp_log.h"
#include "nvs.h"

#include "ux_dimmer.h"

static const char *TAG = "ux_prefs";

#define NVS_NS "groky_ux"

static ux_prefs_t s_prefs = {
    .volume = 60,
    .brightness = 80,
    .auto_bright = true,
    .auto_dim = false,
    .quiet_start_h = 22,
    .quiet_end_h = 7,
    .clock_mode = false,
    .reduced_motion = false,
    .dnd = false,
    .earcon_level = 60,
};
static bool s_have_volume;

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void load_u8(nvs_handle_t h, const char *key, int *out, int lo, int hi)
{
    uint8_t v = 0;
    if (nvs_get_u8(h, key, &v) == ESP_OK) {
        *out = clamp((int)v, lo, hi);
    }
}

static void load_bool(nvs_handle_t h, const char *key, bool *out)
{
    uint8_t v = 0;
    if (nvs_get_u8(h, key, &v) == ESP_OK) {
        *out = v != 0;
    }
}

void ux_prefs_load(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint8_t v = 0;
        if (nvs_get_u8(h, "vol", &v) == ESP_OK) {
            s_prefs.volume = clamp((int)v, 0, 100);
            s_have_volume = true;
        }
        load_u8(h, "bright", &s_prefs.brightness, UX_DIM_MIN_PCT, UX_DIM_MAX_PCT);
        load_bool(h, "autobri", &s_prefs.auto_bright);
        load_bool(h, "autodim", &s_prefs.auto_dim);
        load_u8(h, "q_start", &s_prefs.quiet_start_h, 0, 23);
        load_u8(h, "q_end", &s_prefs.quiet_end_h, 0, 23);
        load_bool(h, "clock", &s_prefs.clock_mode);
        load_bool(h, "rmotion", &s_prefs.reduced_motion);
        load_bool(h, "dnd", &s_prefs.dnd);
        load_u8(h, "earcon", &s_prefs.earcon_level, 0, 100);
        /* "face_eng" (the removed Vector/Pack switch) is ignored: the face is
         * always the vector face. */
        nvs_close(h);
    }
    ESP_LOGI(TAG, "volume %d%s bright %d auto %d autodim %d quiet %02d-%02d clock %d rmotion %d dnd %d earcon %d",
             s_prefs.volume, s_have_volume ? "" : " (default)", s_prefs.brightness, s_prefs.auto_bright, s_prefs.auto_dim,
             s_prefs.quiet_start_h, s_prefs.quiet_end_h, s_prefs.clock_mode, s_prefs.reduced_motion,
             s_prefs.dnd, s_prefs.earcon_level);
}

const ux_prefs_t *ux_prefs(void)
{
    return &s_prefs;
}

bool ux_prefs_have_volume(void)
{
    return s_have_volume;
}

static void save_u8(const char *key, int value)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "nvs open for %s failed", key);
        return;
    }
    esp_err_t err = nvs_set_u8(h, key, (uint8_t)value);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "save %s: %s", key, esp_err_to_name(err));
    }
}

void ux_prefs_set_volume(int volume)
{
    s_prefs.volume = clamp(volume, 0, 100);
    s_have_volume = true;
    save_u8("vol", s_prefs.volume);
}

void ux_prefs_set_brightness(int pct)
{
    s_prefs.brightness = ux_dimmer_clamp_level(pct);
    save_u8("bright", s_prefs.brightness);
}

void ux_prefs_set_auto_bright(bool on)
{
    s_prefs.auto_bright = on;
    save_u8("autobri", on ? 1 : 0);
}

void ux_prefs_set_auto_dim(bool on)
{
    s_prefs.auto_dim = on;
    save_u8("autodim", on ? 1 : 0);
}

void ux_prefs_set_quiet_hours(int start_h, int end_h)
{
    s_prefs.quiet_start_h = clamp(start_h, 0, 23);
    s_prefs.quiet_end_h = clamp(end_h, 0, 23);
    save_u8("q_start", s_prefs.quiet_start_h);
    save_u8("q_end", s_prefs.quiet_end_h);
}

void ux_prefs_set_clock_mode(bool on)
{
    s_prefs.clock_mode = on;
    save_u8("clock", on ? 1 : 0);
}

void ux_prefs_set_reduced_motion(bool on)
{
    s_prefs.reduced_motion = on;
    save_u8("rmotion", on ? 1 : 0);
}

void ux_prefs_set_dnd(bool on)
{
    s_prefs.dnd = on;
    save_u8("dnd", on ? 1 : 0);
}

void ux_prefs_set_earcon_level(int level)
{
    s_prefs.earcon_level = clamp(level, 0, 100);
    save_u8("earcon", s_prefs.earcon_level);
}
