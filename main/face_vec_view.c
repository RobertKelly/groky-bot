#include "face_vec_view.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "audio_pipeline.h"
#include "face_level.h"
#include "face_ppa.h"
#include "face_present.h"
#include "face_ux.h"
#include "face_vec_raster.h"
#include "ota_update.h"
#include "ota_view.h"
#include "face_vec_rig.h"
#include "face_vec_shape.h"
#include "groky_panel.h"

static const char *TAG = "face_vec";

#ifdef CONFIG_GROKY_FACE_SCALE_MILLI
#define FVV_SCALE (((float)CONFIG_GROKY_FACE_SCALE_MILLI / 1000.0f) * GROKY_FACE_PANEL_SCALE)
#else
#define FVV_SCALE (1.25f * GROKY_FACE_PANEL_SCALE)
#endif
#define FVV_W GROKY_PANEL_PX
#define FVV_H GROKY_PANEL_PX
/* 8 rows x 722 floats (23 KB) plus 5 KB of points. Small and hot, so it
 * stays in the cache even though it lives in PSRAM; internal RAM is left
 * to TLS and audio DMA. */
#define FVV_STRIP 8
#define FVV_FRAME_US 33333
#define FVV_FRAME_MS 33
#define FVV_POLL_MS 1
#define FVV_FB_BYTES ((size_t)FVV_W * FVV_H * sizeof(uint16_t))

typedef struct {
    fvr_pose_t pose;
    fvs_geom_t geom;
    int eyes_only;
    uint32_t fg;
    uint32_t bg;
} fvv_job_t;

/* Keep the rig, morph, and job structs (~6.6 KB) in PSRAM so they do not
 * consume internal DMA RAM needed by TLS/AES and SDIO. */
typedef struct {
    fvr_rig_t rig;
    fvs_morph_t morph;
    fvv_job_t worker_job;
    fpr_pace_t pace;
    fpr_slots_t slots;
    fpr_gate_t gate;
    StaticSemaphore_t present_mu_buf;
    StaticSemaphore_t tick_buf;
} fvv_state_t;

static lv_obj_t *s_img;
static lv_image_dsc_t s_dsc;
static uint8_t *s_buf[2];
static fvx_rect_t s_box[2];
static int s_front = -1;
static fvx_rect_t s_front_box;
static void *s_scratch_mem;
static fvx_scratch_t s_scratch;
static fvv_state_t *s_state;
static SemaphoreHandle_t s_mu;
static SemaphoreHandle_t s_present_mu;
static SemaphoreHandle_t s_tick;
static TaskHandle_t s_task;
static esp_timer_handle_t s_frame_timer;
static lv_timer_t *s_poll;
static lv_display_t *s_disp;
static volatile int s_job_buf = -1;
static volatile int s_done_buf = -1;
static volatile int s_render_us;
static bool s_ready;
static volatile bool s_shown;
static int s_fps;
static int s_fps_count;
static int64_t s_fps_us;
static lv_obj_t *s_screen;
static uint32_t s_fg = 0xFFFFFF;
static uint32_t s_bg;
static bool s_full_target;
static bool s_eyes;
static bool s_paint_eyes;
static int s_buf_eyes[2];
static int s_prev_state = -1;
static bool s_prev_asleep;
static unsigned s_level_seq;
static atomic_bool s_ppa_on;
static atomic_bool s_ppa_failed;
static atomic_bool s_ppa_full;
static atomic_int s_ppa_frames;
static bool s_ppa_off;

static const fvx_view_t k_view = {FVV_SCALE, FVV_W / 2.0f, FVV_H / 2.0f, 0};

static void render_into(int b, const fvv_job_t *job)
{
    int64_t t0 = esp_timer_get_time();
    fvx_rect_t box;
    fvx_view_t view = k_view;
    view.eyes_only = job->eyes_only;
    if (fvx_render(&job->geom, &job->pose, &view, s_buf[b], FVV_W, FVV_H, FVV_W, &s_box[b], &box, &s_scratch,
                   NULL) == 0) {
        s_box[b] = box;
        s_buf_eyes[b] = job->eyes_only;
    }
    s_render_us = (int)(esp_timer_get_time() - t0);
}

static void paint_image(void)
{
    if (s_img == NULL) {
        return;
    }
    lv_obj_set_style_image_recolor(s_img, lv_color_hex(s_paint_eyes ? s_bg : s_fg), 0);
    lv_obj_set_style_image_recolor_opa(s_img, LV_OPA_COVER, 0);
}

static void paint_screen(void)
{
    if (s_screen == NULL) {
        return;
    }
    lv_obj_set_style_bg_color(s_screen, lv_color_hex(s_paint_eyes ? s_fg : s_bg), 0);
    lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
}

static void count_frames(int n)
{
    s_fps_count += n;
    int64_t now = esp_timer_get_time();
    if (s_fps_us == 0) {
        s_fps_us = now;
    }
    if (now - s_fps_us >= 1000000) {
        s_fps = s_fps_count;
        s_fps_count = 0;
        s_fps_us = now;
    }
}

static void snapshot_locked(void);

static void step_locked(int dt)
{
    fvr_set_reduced_motion(&s_state->rig, face_ux_reduced_motion());
    if (fvr_mood(&s_state->rig) == FVR_MOOD_SPEAKING) {
        int rms = audio_pipeline_ref_rms();
        if (rms > 0) {
            fvr_set_energy(&s_state->rig, (float)(rms - 200) / 4000.0f);
        }
    } else if (fvr_mood(&s_state->rig) == FVR_MOOD_LISTENING) {
        unsigned seq = face_level_mic_seq();
        if (seq != s_level_seq) {
            s_level_seq = seq;
            fvr_set_listen_level(&s_state->rig, (float)face_level_mic_permille() / 1000.0f);
        }
    }
    fvr_step(&s_state->rig, dt);
    fvs_morph_step(&s_state->morph, dt);
    if (s_full_target && !s_eyes && !fvs_morph_active(&s_state->morph)) {
        s_eyes = true;
    }
    snapshot_locked();
}

static void snapshot_locked(void)
{
    fvr_pose(&s_state->rig, &s_state->worker_job.pose);
    fvs_morph_geom(&s_state->morph, &s_state->worker_job.geom);
    s_state->worker_job.eyes_only = s_eyes ? 1 : 0;
    s_state->worker_job.fg = s_fg;
    s_state->worker_job.bg = s_bg;
}

static bool compose_ppa(int b, const fvv_job_t *job)
{
    bool shown = false;
    if (!atomic_load(&s_ppa_on) || s_present_mu == NULL) {
        return false;
    }
    xSemaphoreTake(s_present_mu, portMAX_DELAY);
    if (atomic_load(&s_ppa_on) && !atomic_load(&s_ppa_failed)) {
        void *fb = esp_lv_adapter_dummy_draw_get_free_buf(s_disp);
        if (atomic_exchange(&s_ppa_full, false)) {
            fpr_slots_reset(&s_state->slots);
        }
        if (fb != NULL) {
            uint32_t ink = job->eyes_only ? job->bg : job->fg;
            uint32_t paper = job->eyes_only ? job->fg : job->bg;
            fvx_rect_t r = fpr_region(&s_state->slots, fb, s_box[b], ink, paper, FVV_W, FVV_H);
            if (face_ppa_blend(fb, FVV_FB_BYTES, s_buf[b], r, ink, paper) &&
                esp_lv_adapter_dummy_draw_flush_buf(s_disp, fb) == ESP_OK) {
                shown = true;
            } else {
                fpr_slots_reset(&s_state->slots);
                atomic_store(&s_ppa_failed, true);
            }
        } else {
            atomic_store(&s_ppa_failed, true);
        }
    }
    xSemaphoreGive(s_present_mu);
    return shown;
}

static void produce_frame(void)
{
    int dt = 0;
    int b;
    if (s_state == NULL || !s_shown || ota_update_holds_screen()) {
        return;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (!fpr_pace_due(&s_state->pace, esp_timer_get_time(), &dt)) {
        xSemaphoreGive(s_mu);
        return;
    }
    step_locked(dt);
    if (s_done_buf >= 0) {
        b = s_done_buf;
        s_done_buf = -1;
    } else {
        b = s_front == 0 ? 1 : 0;
    }
    s_job_buf = b;
    xSemaphoreGive(s_mu);
    render_into(b, &s_state->worker_job);
    if (compose_ppa(b, &s_state->worker_job)) {
        atomic_fetch_add(&s_ppa_frames, 1);
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_done_buf = b;
    s_job_buf = -1;
    xSemaphoreGive(s_mu);
}

static void frame_timer_cb(void *arg)
{
    (void)arg;
    if (s_tick != NULL) {
        xSemaphoreGive(s_tick);
    }
}

/* Core 1, priority 3: below the AFE (5) and wake (4) tasks, like the pack
 * decoder. No malloc and no storage access in the loop. */
static void render_task(void *arg)
{
    (void)arg;
    while (true) {
        xSemaphoreTake(s_tick, portMAX_DELAY);
        produce_frame();
    }
}

static lv_area_t to_area(fvx_rect_t r)
{
    lv_area_t a;
    if (r.x1 <= r.x0 || r.y1 <= r.y0) {
        r.x0 = r.y0 = 0;
        r.x1 = r.y1 = 1;
    }
    a.x1 = (int32_t)r.x0;
    a.y1 = (int32_t)r.y0;
    a.x2 = (int32_t)r.x1 - 1;
    a.y2 = (int32_t)r.y1 - 1;
    return a;
}

static void kick_refresh(void)
{
    lv_timer_t *refr = s_disp != NULL ? lv_display_get_refr_timer(s_disp) : NULL;
    if (refr != NULL) {
        lv_timer_ready(refr);
    }
}

static void present(int b)
{
    fvx_rect_t dirty = fvx_rect_union(s_front_box, s_box[b]);
    lv_area_t area;
    bool ppa = atomic_load(&s_ppa_on);
    s_dsc.data = s_buf[b];
    if ((s_buf_eyes[b] != 0) != s_paint_eyes) {
        s_paint_eyes = s_buf_eyes[b] != 0;
        paint_image();
        paint_screen();
        dirty.x0 = 0;
        dirty.y0 = 0;
        dirty.x1 = FVV_W;
        dirty.y1 = FVV_H;
    }
#if defined(LV_CACHE_DEF_SIZE) && LV_CACHE_DEF_SIZE > 0
    lv_image_cache_drop(&s_dsc);
#endif
    s_front_box = s_box[b];
    if (ppa) {
        return;
    }
    area = to_area(dirty);
    lv_obj_invalidate_area(s_img, &area);
    kick_refresh();
    count_frames(1);
}

static int take_done(void)
{
    int done;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    done = s_done_buf;
    s_done_buf = -1;
    if (done >= 0) {
        s_front = done;
    }
    xSemaphoreGive(s_mu);
    return done;
}

static bool layer_quiet(lv_obj_t *layer, lv_obj_t *skip)
{
    uint32_t n;
    uint32_t i;
    if (layer == NULL) {
        return true;
    }
    n = lv_obj_get_child_count(layer);
    for (i = 0; i < n; i++) {
        lv_obj_t *child = lv_obj_get_child(layer, (int32_t)i);
        if (child != skip && !lv_obj_has_flag(child, LV_OBJ_FLAG_HIDDEN)) {
            return false;
        }
    }
    return true;
}

static bool ppa_capable(void)
{
    return s_disp != NULL && s_task != NULL && s_present_mu != NULL && !s_ppa_off &&
           !atomic_load(&s_ppa_failed) && ota_view_ppa_allowed(ota_update_progress(), ota_update_busy()) &&
           lv_display_get_rotation(s_disp) == LV_DISPLAY_ROTATION_0 &&
           lv_display_get_color_format(s_disp) == LV_COLOR_FORMAT_RGB565 &&
           lv_display_get_horizontal_resolution(s_disp) == FVV_W &&
           lv_display_get_vertical_resolution(s_disp) == FVV_H;
}

static bool only_face_visible(void)
{
    return s_shown && s_screen != NULL && lv_screen_active() == s_screen && layer_quiet(s_screen, s_img) &&
           layer_quiet(lv_layer_top(), NULL) && layer_quiet(lv_layer_sys(), NULL);
}

static void ppa_enter(void)
{
    if (!face_ppa_ready() && !face_ppa_init(FVV_W, FVV_H)) {
        s_ppa_off = true;
        return;
    }
    xSemaphoreTake(s_present_mu, portMAX_DELAY);
    if (esp_lv_adapter_set_dummy_draw(s_disp, true) == ESP_OK) {
        fpr_slots_reset(&s_state->slots);
        atomic_store(&s_ppa_full, false);
        lv_obj_add_flag(s_img, LV_OBJ_FLAG_HIDDEN);
        atomic_store(&s_ppa_on, true);
        if (s_poll != NULL) {
            lv_timer_set_period(s_poll, FVV_FRAME_MS);
        }
    } else {
        s_ppa_off = true;
    }
    xSemaphoreGive(s_present_mu);
    ESP_LOGI(TAG, "face on the PPA path: %s", atomic_load(&s_ppa_on) ? "on" : "unavailable");
}

static void ppa_exit(void)
{
    int done;
    xSemaphoreTake(s_present_mu, portMAX_DELAY);
    atomic_store(&s_ppa_on, false);
    done = take_done();
    if (done >= 0) {
        present(done);
    }
    if (s_shown) {
        lv_obj_remove_flag(s_img, LV_OBJ_FLAG_HIDDEN);
    }
    esp_lv_adapter_set_dummy_draw(s_disp, false);
    xSemaphoreGive(s_present_mu);
    if (s_screen != NULL) {
        lv_obj_invalidate(s_screen);
    }
    if (s_poll != NULL) {
        lv_timer_set_period(s_poll, FVV_POLL_MS);
    }
    kick_refresh();
}

static void update_path(void)
{
    bool want = fpr_gate_update(&s_state->gate, ppa_capable() && only_face_visible()) != 0;
    bool on = atomic_load(&s_ppa_on);
    if (on && (!want || atomic_load(&s_ppa_failed))) {
        if (atomic_load(&s_ppa_failed)) {
            ESP_LOGW(TAG, "PPA present failed, back on the LVGL path");
            s_ppa_off = true;
        }
        ppa_exit();
    } else if (!on && want) {
        ppa_enter();
    }
}

static void lvgl_side(void)
{
    int done;
    if (s_img == NULL || s_state == NULL || ota_update_holds_screen()) {
        return;
    }
    if (s_task == NULL) {
        produce_frame();
    }
    if (atomic_load(&s_ppa_on)) {
        count_frames(atomic_exchange(&s_ppa_frames, 0));
    }
    done = take_done();
    if (done >= 0) {
        present(done);
    }
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    lvgl_side();
}

void face_vec_view_attach(lv_obj_t *screen, int shape, uint32_t rgb, bool shown)
{
    int64_t t0 = esp_timer_get_time();
    size_t frame = (size_t)FVV_W * FVV_H;
    s_buf[0] = heap_caps_calloc(1, frame, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_buf[1] = heap_caps_calloc(1, frame, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_scratch_mem = heap_caps_malloc(fvx_scratch_bytes(FVV_W, FVV_STRIP), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_state = heap_caps_calloc(1, sizeof(*s_state), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_mu = xSemaphoreCreateMutex();
    if (s_buf[0] == NULL || s_buf[1] == NULL || s_scratch_mem == NULL || s_state == NULL || s_mu == NULL) {
        ESP_LOGE(TAG, "vector face buffers unavailable");
        return;
    }
    s_present_mu = xSemaphoreCreateMutexStatic(&s_state->present_mu_buf);
    s_tick = xSemaphoreCreateBinaryStatic(&s_state->tick_buf);
    fvx_scratch_bind(&s_scratch, s_scratch_mem, FVV_W, FVV_STRIP);
    fvr_init(&s_state->rig, esp_random() | 1u);
    fvs_morph_init(&s_state->morph, shape);
    fpr_slots_reset(&s_state->slots);
    fpr_gate_init(&s_state->gate);
    s_screen = screen;
    s_disp = lv_obj_get_display(screen);
    s_fg = rgb;
    s_full_target = fvs_is_full(shape);
    s_eyes = s_full_target;

    memset(&s_dsc, 0, sizeof(s_dsc));
    s_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_dsc.header.cf = LV_COLOR_FORMAT_A8;
    s_dsc.header.w = FVV_W;
    s_dsc.header.h = FVV_H;
    s_dsc.header.stride = FVV_W;
    s_dsc.data_size = (uint32_t)frame;
    s_dsc.data = s_buf[0];

    /* First frame now, on this task: boot shows a face with no wait. */
    {
        snapshot_locked();
        s_paint_eyes = s_eyes;
        s_box[0].x0 = s_box[0].y0 = 0;
        s_box[0].x1 = FVV_W;
        s_box[0].y1 = FVV_H;
        render_into(0, &s_state->worker_job);
        s_front = 0;
        s_front_box = s_box[0];
    }

    s_img = lv_image_create(screen);
    lv_obj_remove_flag(s_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_img, LV_OBJ_FLAG_SCROLLABLE);
    lv_image_set_src(s_img, &s_dsc);
    lv_obj_set_pos(s_img, 0, 0);
    lv_obj_set_size(s_img, FVV_W, FVV_H);
    face_vec_view_set_color(rgb);
    fpr_pace_init(&s_state->pace, FVV_FRAME_US, esp_timer_get_time());

    /* Stack in PSRAM: render_task never touches NVS or SPI flash. */
    if (s_tick == NULL || s_present_mu == NULL ||
        xTaskCreatePinnedToCoreWithCaps(render_task, "face_vec", 6144, NULL, 3, &s_task, 1,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW(TAG, "render task failed, drawing on the LVGL task");
        s_task = NULL;
    }
    if (s_task != NULL) {
        const esp_timer_create_args_t args = {
            .callback = frame_timer_cb,
            .name = "face_frame",
        };
        if (esp_timer_create(&args, &s_frame_timer) != ESP_OK ||
            esp_timer_start_periodic(s_frame_timer, FVV_FRAME_US) != ESP_OK) {
            ESP_LOGE(TAG, "frame clock unavailable");
        }
    }
#if CONFIG_GROKY_FACE_PPA
    if (s_task != NULL && !face_ppa_init(FVV_W, FVV_H)) {
        s_ppa_off = true;
    }
#else
    s_ppa_off = true;
#endif
    s_poll = lv_timer_create(poll_cb, FVV_POLL_MS, NULL);
    s_ready = true;
    face_vec_view_show(shown);
    ESP_LOGI(TAG, "vector face %s up in %d ms (first frame %d us, %u KB PSRAM, static tables %u B)",
             fvs_shape_name(shape), (int)((esp_timer_get_time() - t0) / 1000), s_render_us,
             (unsigned)((2 * frame + fvx_scratch_bytes(FVV_W, FVV_STRIP)) / 1024),
             (unsigned)(face_vec_shape_footprint_bytes() + face_vec_rig_footprint_bytes() +
                        face_vec_raster_footprint_bytes()));
}

void face_vec_view_show(bool on)
{
    bool show = on && s_ready;
    if (s_img == NULL) {
        s_shown = show;
        return;
    }
    if (show) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        fpr_pace_init(&s_state->pace, FVV_FRAME_US, esp_timer_get_time());
        xSemaphoreGive(s_mu);
        s_shown = true;
        if (!atomic_load(&s_ppa_on)) {
            lv_obj_remove_flag(s_img, LV_OBJ_FLAG_HIDDEN);
            lv_obj_invalidate(s_img);
        }
    } else {
        s_shown = false;
        if (atomic_load(&s_ppa_on)) {
            fpr_gate_init(&s_state->gate);
            ppa_exit();
        }
        lv_obj_add_flag(s_img, LV_OBJ_FLAG_HIDDEN);
    }
}

void face_vec_view_tick(void)
{
    if (s_img == NULL || s_state == NULL) {
        return;
    }
    update_path();
    lvgl_side();
}

void face_vec_view_set_state(groky_state_t state, bool asleep)
{
    fvr_mood_t mood = FVR_MOOD_IDLE;
    if (!s_ready) {
        return;
    }
    if (asleep) {
        mood = FVR_MOOD_SLEEPY;
    } else {
        switch (state) {
        case GROKY_STATE_LISTENING:
            mood = FVR_MOOD_LISTENING;
            break;
        case GROKY_STATE_THINKING:
            mood = FVR_MOOD_THINKING;
            break;
        case GROKY_STATE_SPEAKING:
            mood = FVR_MOOD_SPEAKING;
            break;
        case GROKY_STATE_ERROR:
            mood = FVR_MOOD_BLOCKED;
            break;
        case GROKY_STATE_IDLE:
        default:
            mood = FVR_MOOD_IDLE;
            break;
        }
    }
    int prev = s_prev_state;
    bool was_asleep = s_prev_asleep;
    s_prev_state = (int)state;
    s_prev_asleep = asleep;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (prev == (int)state && was_asleep == asleep) {
        if (!fvr_mood_transient(&s_state->rig)) {
            fvr_set_mood(&s_state->rig, mood);
        }
    } else if (!asleep && prev == GROKY_STATE_IDLE && state == GROKY_STATE_LISTENING) {
        fvr_flash_mood(&s_state->rig, FVR_MOOD_SURPRISED, FVR_WAKE_FLASH_MS, FVR_MOOD_LISTENING);
    } else if (!asleep && prev == GROKY_STATE_SPEAKING && state == GROKY_STATE_IDLE) {
        fvr_set_mood(&s_state->rig, FVR_MOOD_HAPPY);
    } else if (!asleep && prev == GROKY_STATE_SPEAKING && state == GROKY_STATE_LISTENING) {
        fvr_flash_mood(&s_state->rig, FVR_MOOD_HAPPY, FVR_DONE_FLASH_MS, FVR_MOOD_LISTENING);
    } else {
        fvr_set_mood(&s_state->rig, mood);
    }
    xSemaphoreGive(s_mu);
}

void face_vec_view_set_working(bool on)
{
    if (s_ready) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        fvr_set_working(&s_state->rig, on);
        xSemaphoreGive(s_mu);
    }
}

static bool apply_sequence_locked(const char *name)
{
    int mood;
    if (strcmp(name, "blink") == 0) {
        fvr_blink(&s_state->rig);
        return true;
    }
    if (strcmp(name, "double_blink") == 0) {
        fvr_double_blink(&s_state->rig);
        return true;
    }
    mood = fvr_clip_from_name(name);
    if (mood > 0) {
        fvr_play(&s_state->rig, (fvr_clip_t)mood, 1.0f);
        return true;
    }
    mood = fvr_mood_from_name(name);
    if (mood < 0) {
        return false;
    }
    fvr_set_mood(&s_state->rig, (fvr_mood_t)mood);
    return true;
}

bool face_vec_view_set_sequence(const char *name)
{
    bool ok;
    if (!s_ready || name == NULL) {
        return false;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    ok = apply_sequence_locked(name);
    xSemaphoreGive(s_mu);
    return ok;
}

void face_vec_view_set_shape(int shape, bool morph)
{
    if (!s_ready || shape < 0 || shape > FVS_SHAPE_FULL) {
        return;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_full_target = fvs_is_full(shape);
    if (!s_full_target) {
        s_eyes = false;
    }
    if (morph && s_shown) {
        fvs_morph_start(&s_state->morph, shape, FVS_MORPH_MS);
    } else {
        fvs_morph_jump(&s_state->morph, shape);
        s_eyes = s_full_target;
    }
    xSemaphoreGive(s_mu);
}

void face_vec_view_set_color(uint32_t rgb)
{
    s_fg = rgb;
    if (s_img == NULL) {
        return;
    }
    paint_image();
    if (s_paint_eyes) {
        paint_screen();
    }
}

void face_vec_view_set_backdrop(uint32_t rgb)
{
    s_bg = rgb;
    if (s_img != NULL && s_paint_eyes) {
        paint_image();
    }
}

bool face_vec_view_fullscreen(void)
{
    return s_full_target;
}

void face_vec_view_set_followup(bool on)
{
    if (s_ready) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        fvr_set_attentive(&s_state->rig, on);
        xSemaphoreGive(s_mu);
    }
}

void face_vec_view_touch(int x, int y)
{
    if (!s_ready) {
        return;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    fvr_touch(&s_state->rig, ((float)x - FVV_W / 2.0f) / (FVV_W / 2.0f), ((float)y - FVV_H / 2.0f) / (FVV_H / 2.0f));
    xSemaphoreGive(s_mu);
}

void face_vec_view_refresh(void)
{
    lv_area_t area;
    if (s_img == NULL || !s_shown) {
        return;
    }
    if (atomic_load(&s_ppa_on)) {
        atomic_store(&s_ppa_full, true);
        return;
    }
    area = to_area(s_front_box);
    lv_obj_invalidate_area(s_img, &area);
    kick_refresh();
}

void face_vec_view_pop(void)
{
    if (s_ready) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        fvr_pop(&s_state->rig);
        xSemaphoreGive(s_mu);
    }
}

void face_vec_view_stats(int *render_ms, int *fps)
{
    if (render_ms != NULL) {
        *render_ms = s_render_us / 1000;
    }
    if (fps != NULL) {
        *fps = s_fps;
    }
}
