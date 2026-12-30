#include "micro_wake.h"

#include <new>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "frontend.h"
#include "frontend_util.h"
#include "tensorflow/lite/micro/micro_allocator.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/micro/micro_resource_variable.h"
#include "tensorflow/lite/micro/schema/schema_generated.h"

#include "groky.h"
#include "mww_decide.h"
#include "mww_manifest.h"
#include "wake_models_gen.h"

static const char *TAG = "mww";

#define MWW_OP_COUNT 13
typedef tflite::MicroMutableOpResolver<MWW_OP_COUNT> mww_resolver_t;

#define MWW_VAR_ARENA_SIZE 2048
#define MWW_MAX_VARIABLES 20
#define MWW_ARENA_ALIGN 16
#define MWW_LOG_INTERVAL_MS 1000u
#define MWW_ALIVE_INTERVAL_US 30000000LL

#define MWW_PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

#define MWW_SLOT_COUNT MICRO_WAKE_MAX_MODELS

typedef struct {
    char name[MICRO_WAKE_WORD_MAX];
    const uint8_t *start;
    const uint8_t *end;
    int cutoff_milli;
    int window;
    int arena_size;
} mww_model_t;

typedef struct {
    char name[MICRO_WAKE_WORD_MAX];
    mww_stride_t stride;
    mww_decider_t decider;
    mww_diag_t diag;
    alignas(16) uint8_t resolver_mem[sizeof(mww_resolver_t)];
    alignas(16) uint8_t interpreter_mem[sizeof(tflite::MicroInterpreter)];
    mww_resolver_t *resolver;
    tflite::MicroInterpreter *interpreter;
    tflite::MicroResourceVariables *variables;
    uint8_t *arena;
    uint8_t *var_arena;
    uint8_t *model_copy;
    int8_t *input;
    uint32_t inferences;
    uint8_t alive_peak;
    int64_t invoke_us;
    int last_prob_milli;
    int last_peak_milli;
    int last_avg_milli;
    int feed_prob_milli;
    int feed_peak_milli;
    int feed_avg_milli;
} mww_slot_t;

typedef struct {
    struct FrontendState frontend;
    int8_t slice[MWW_FEATURE_SIZE];
    mww_slot_t slots[MWW_SLOT_COUNT];
    int slot_count;
    int64_t alive_us;
} mww_engine_t;

static mww_engine_t *s_eng;
static bool s_ready;

static bool register_ops(mww_resolver_t *r)
{
    return r->AddCallOnce() == kTfLiteOk && r->AddVarHandle() == kTfLiteOk && r->AddReadVariable() == kTfLiteOk &&
           r->AddAssignVariable() == kTfLiteOk && r->AddReshape() == kTfLiteOk &&
           r->AddConcatenation() == kTfLiteOk && r->AddStridedSlice() == kTfLiteOk &&
           r->AddConv2D() == kTfLiteOk && r->AddDepthwiseConv2D() == kTfLiteOk && r->AddSplitV() == kTfLiteOk &&
           r->AddFullyConnected() == kTfLiteOk && r->AddLogistic() == kTfLiteOk && r->AddQuantize() == kTfLiteOk;
}

static bool frontend_start(struct FrontendState *state)
{
    struct FrontendConfig config;
    FrontendFillConfigWithDefaults(&config);
    config.window.size_ms = 30;
    config.window.step_size_ms = MWW_STEP_MS;
    config.filterbank.num_channels = MWW_FEATURE_SIZE;
    config.filterbank.lower_band_limit = 125.0f;
    config.filterbank.upper_band_limit = 7500.0f;
    config.noise_reduction.smoothing_bits = 10;
    config.noise_reduction.even_smoothing = 0.025f;
    config.noise_reduction.odd_smoothing = 0.06f;
    config.noise_reduction.min_signal_remaining = 0.05f;
    config.pcan_gain_control.enable_pcan = 1;
    config.pcan_gain_control.strength = 0.95f;
    config.pcan_gain_control.offset = 80.0f;
    config.pcan_gain_control.gain_bits = 21;
    config.log_scale.enable_log = 1;
    config.log_scale.scale_shift = 6;
    return FrontendPopulateState(&config, state, GROKY_SAMPLE_RATE_HZ) != 0;
}

static const uint8_t *model_data(mww_slot_t *s, const uint8_t *model, size_t len)
{
    if (((uintptr_t)model % MWW_ARENA_ALIGN) == 0) {
        return model;
    }
    s->model_copy = (uint8_t *)heap_caps_aligned_alloc(MWW_ARENA_ALIGN, len, MWW_PSRAM);
    if (s->model_copy == NULL) {
        return NULL;
    }
    memcpy(s->model_copy, model, len);
    return s->model_copy;
}

static bool check_tensors(tflite::MicroInterpreter *it, int *stride)
{
    TfLiteTensor *in = it->input(0);
    TfLiteTensor *out = it->output(0);
    if (in == NULL || out == NULL) {
        return false;
    }
    if (in->type != kTfLiteInt8 || in->dims->size != 3 || in->dims->data[0] != 1 ||
        in->dims->data[2] != MWW_FEATURE_SIZE) {
        ESP_LOGE(TAG, "input is not int8 [1, n, %d]", MWW_FEATURE_SIZE);
        return false;
    }
    if (out->type != kTfLiteUInt8 || out->bytes != 1) {
        ESP_LOGE(TAG, "output is not one uint8 probability");
        return false;
    }
    *stride = in->dims->data[1];
    ESP_LOGI(TAG, "input int8 [1, %d, %d] scale %.5f zero %d, output uint8 scale %.5f zero %d", *stride,
             MWW_FEATURE_SIZE, (double)in->params.scale, (int)in->params.zero_point, (double)out->params.scale,
             (int)out->params.zero_point);
    return true;
}

static void slot_free(mww_slot_t *s)
{
    if (s->interpreter != NULL) {
        s->interpreter->~MicroInterpreter();
    }
    if (s->resolver != NULL) {
        s->resolver->~mww_resolver_t();
    }
    heap_caps_free(s->arena);
    heap_caps_free(s->var_arena);
    heap_caps_free(s->model_copy);
}

static void engine_free(mww_engine_t *e)
{
    if (e == NULL) {
        return;
    }
    for (int i = 0; i < e->slot_count; i++) {
        slot_free(&e->slots[i]);
    }
    if (e->frontend.window.coefficients != NULL) {
        FrontendFreeStateContents(&e->frontend);
    }
    heap_caps_free(e);
}

static bool engine_load(mww_engine_t *e);

static bool blob_json_len(const wake_model_blob_t *blob, size_t *len)
{
    if (blob->json == NULL || blob->json_end == NULL || blob->json_end < blob->json) {
        return false;
    }
    *len = (size_t)(blob->json_end - blob->json);
    if (*len > 0 && blob->json[*len - 1] == '\0') {
        *len -= 1;
    }
    return *len > 0;
}

static bool model_from_blob(const wake_model_blob_t *blob, mww_model_t *out)
{
    mww_manifest_t manifest;
    size_t json_len = 0;
    char tflite_name[MWW_MODEL_FILE_MAX];

    memset(out, 0, sizeof(*out));
    if (blob->stem == NULL || blob->tflite == NULL || blob->tflite_end == NULL || blob->tflite_end <= blob->tflite) {
        ESP_LOGE(TAG, "wake model blob is incomplete");
        return false;
    }
    if (!blob_json_len(blob, &json_len) || !mww_manifest_parse(blob->json, json_len, &manifest)) {
        ESP_LOGE(TAG, "%s.json is missing or not a microWakeWord (v2 manifest format) file", blob->stem);
        return false;
    }
    if (snprintf(tflite_name, sizeof(tflite_name), "%s.tflite", blob->stem) >= (int)sizeof(tflite_name) ||
        !mww_manifest_model_matches(&manifest, tflite_name)) {
        ESP_LOGE(TAG, "%s.json model %s does not match %s.tflite", blob->stem, manifest.model_file, blob->stem);
        return false;
    }
    memcpy(out->name, manifest.wake_word, sizeof(out->name));
    out->start = blob->tflite;
    out->end = blob->tflite_end;
    out->cutoff_milli = manifest.probability_cutoff_milli;
    out->window = manifest.sliding_window_size;
    out->arena_size = manifest.tensor_arena_size;
    return true;
}

bool micro_wake_start(void)
{
    if (s_ready) {
        return true;
    }
    mww_engine_t *e = (mww_engine_t *)heap_caps_aligned_calloc(16, 1, sizeof(mww_engine_t), MWW_PSRAM);
    if (e == NULL) {
        ESP_LOGE(TAG, "no PSRAM for the engine");
        return false;
    }
    if (!engine_load(e)) {
        engine_free(e);
        return false;
    }
    s_eng = e;
    s_ready = true;
    return true;
}

static bool slot_load(mww_slot_t *s, const mww_model_t *m)
{
    memcpy(s->name, m->name, sizeof(s->name));
    size_t len = (size_t)(m->end - m->start);
    const uint8_t *data = model_data(s, m->start, len);
    if (data == NULL) {
        ESP_LOGE(TAG, "\"%s\": no PSRAM for an aligned model copy", s->name);
        return false;
    }
    const tflite::Model *model = tflite::GetModel(data);
    if (model->version() != TFLITE_SCHEMA_VERSION) {
        ESP_LOGE(TAG, "\"%s\": model schema %u, expected %d", s->name, (unsigned)model->version(),
                 TFLITE_SCHEMA_VERSION);
        return false;
    }
    size_t arena_size = ((size_t)m->arena_size + MWW_ARENA_ALIGN - 1) & ~(size_t)(MWW_ARENA_ALIGN - 1);
    s->arena = (uint8_t *)heap_caps_aligned_alloc(MWW_ARENA_ALIGN, arena_size, MWW_PSRAM);
    s->var_arena = (uint8_t *)heap_caps_aligned_alloc(MWW_ARENA_ALIGN, MWW_VAR_ARENA_SIZE, MWW_PSRAM);
    if (s->arena == NULL || s->var_arena == NULL) {
        ESP_LOGE(TAG, "\"%s\": no PSRAM for the %u byte tensor arena", s->name, (unsigned)arena_size);
        return false;
    }
    s->resolver = new (s->resolver_mem) mww_resolver_t();
    if (!register_ops(s->resolver)) {
        ESP_LOGE(TAG, "\"%s\": op registration failed", s->name);
        return false;
    }
    tflite::MicroAllocator *var_alloc = tflite::MicroAllocator::Create(s->var_arena, MWW_VAR_ARENA_SIZE);
    s->variables = var_alloc != NULL ? tflite::MicroResourceVariables::Create(var_alloc, MWW_MAX_VARIABLES) : NULL;
    if (s->variables == NULL) {
        ESP_LOGE(TAG, "\"%s\": resource variables failed", s->name);
        return false;
    }
    s->interpreter = new (s->interpreter_mem)
        tflite::MicroInterpreter(model, *s->resolver, s->arena, arena_size, s->variables);
    if (s->interpreter->AllocateTensors() != kTfLiteOk) {
        ESP_LOGE(TAG, "\"%s\": AllocateTensors failed in a %u byte arena", s->name, (unsigned)arena_size);
        return false;
    }
    int stride = 0;
    if (!check_tensors(s->interpreter, &stride) || !mww_stride_init(&s->stride, stride)) {
        ESP_LOGE(TAG, "\"%s\": unusable input or output tensor", s->name);
        return false;
    }
    s->input = s->interpreter->input(0)->data.int8;
    mww_decider_init(&s->decider, m->cutoff_milli, m->window, CONFIG_GROKY_MWW_COOLDOWN_MS);
    mww_diag_init(&s->diag);
    ESP_LOGI(TAG, "\"%s\" ready: model %u bytes%s, arena %u of %u bytes used (PSRAM), stride %d x %d ms, "
             "cutoff %d/1000 (%u/255), window %d, cooldown %d ms",
             s->name, (unsigned)len, s->model_copy != NULL ? " (aligned copy)" : "",
             (unsigned)s->interpreter->arena_used_bytes(), (unsigned)arena_size, stride, MWW_STEP_MS,
             m->cutoff_milli, (unsigned)s->decider.cutoff, s->decider.window,
             CONFIG_GROKY_MWW_COOLDOWN_MS);
    return true;
}

static bool engine_load(mww_engine_t *e)
{
    int count = wake_model_blob_count;
    if (count < 1 || count > MWW_SLOT_COUNT) {
        ESP_LOGE(TAG, "wake model count %d is outside 1..%d", count, MWW_SLOT_COUNT);
        return false;
    }
    e->slot_count = count;
    for (int i = 0; i < count; i++) {
        mww_model_t model;
        if (!model_from_blob(&wake_model_blobs[i], &model) || !slot_load(&e->slots[i], &model)) {
            return false;
        }
    }
    if (!frontend_start(&e->frontend)) {
        ESP_LOGE(TAG, "frontend allocation failed");
        return false;
    }
    e->alive_us = esp_timer_get_time();
    return true;
}

bool micro_wake_ready(void)
{
    return s_ready;
}

int micro_wake_model_count(void)
{
    return s_ready && s_eng != NULL ? s_eng->slot_count : 0;
}

const char *micro_wake_model_name(int index)
{
    if (!s_ready || s_eng == NULL || index < 0 || index >= s_eng->slot_count) {
        return NULL;
    }
    return s_eng->slots[index].name;
}

bool micro_wake_model_score(int index, micro_wake_hit_t *hit)
{
    const mww_slot_t *s;
    if (!s_ready || s_eng == NULL || hit == NULL || index < 0 || index >= s_eng->slot_count) {
        return false;
    }
    s = &s_eng->slots[index];
    hit->name = s->name;
    hit->prob_milli = s->feed_avg_milli > 0 ? s->feed_prob_milli : s->last_prob_milli;
    hit->peak_milli = s->feed_avg_milli > 0 ? s->feed_peak_milli : s->last_peak_milli;
    hit->avg_milli = s->feed_avg_milli > 0 ? s->feed_avg_milli : s->last_avg_milli;
    hit->cutoff_milli = mww_prob_milli(s->decider.cutoff);
    hit->window = s->decider.window;
    return true;
}

static void slot_reset(mww_slot_t *s)
{
    mww_stride_reset(&s->stride);
    memset(s->input, 0, (size_t)s->stride.stride * MWW_FEATURE_SIZE);
    s->interpreter->Reset();
    s->variables->ResetAll();
    mww_decider_reset(&s->decider);
    mww_diag_init(&s->diag);
    s->last_prob_milli = 0;
    s->last_peak_milli = 0;
    s->last_avg_milli = 0;
    s->feed_prob_milli = 0;
    s->feed_peak_milli = 0;
    s->feed_avg_milli = 0;
}

void micro_wake_reset(const char *why)
{
    if (!s_ready) {
        return;
    }
    mww_engine_t *e = s_eng;
    FrontendReset(&e->frontend);
    for (int i = 0; i < e->slot_count; i++) {
        slot_reset(&e->slots[i]);
    }
    ESP_LOGI(TAG, "reset (%s)", why != NULL ? why : "");
}

static TfLiteStatus invoke(tflite::MicroInterpreter *it)
{
#if CONFIG_IDF_TARGET_ESP32P4
    uint32_t cfg;
    vTaskSuspendAll();
    asm volatile("esp.movx.r.cfg x29\n\tmv %0, x29" : "=r"(cfg) : : "x29");
    TfLiteStatus status = it->Invoke();
    asm volatile("mv x29, %0\n\tesp.movx.w.cfg x29" : : "r"(cfg) : "x29");
    xTaskResumeAll();
    return status;
#else
    return it->Invoke();
#endif
}

static bool slot_run(mww_slot_t *s, const int8_t slice[MWW_FEATURE_SIZE], uint8_t *prob)
{
    *prob = 0;
    if (!mww_stride_push(&s->stride, s->input, slice)) {
        return false;
    }
    int64_t t0 = esp_timer_get_time();
    if (invoke(s->interpreter) != kTfLiteOk) {
        ESP_LOGW(TAG, "\"%s\": invoke failed", s->name);
        return false;
    }
    s->invoke_us = esp_timer_get_time() - t0;
    *prob = s->interpreter->output(0)->data.uint8[0];
    s->inferences++;
    if (*prob > s->alive_peak) {
        s->alive_peak = *prob;
    }
    return true;
}

static void slot_log_score(mww_slot_t *s, uint8_t prob, const mww_event_t *ev)
{
    if (CONFIG_GROKY_MWW_LOG_FLOOR_MILLI >= 1000) {
        return;
    }
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
    uint8_t floor = mww_cutoff_u8(CONFIG_GROKY_MWW_LOG_FLOOR_MILLI);
    if (mww_diag_note(&s->diag, now_ms, prob, ev->avg, floor, MWW_LOG_INTERVAL_MS)) {
        ESP_LOGI(TAG, "\"%s\": score peak %d/1000, window avg peak %d/1000, cutoff %d/1000%s", s->name,
                 mww_prob_milli(s->diag.peak), mww_prob_milli(s->diag.peak_avg), mww_prob_milli(ev->cutoff),
                 s->decider.ignore < 0 ? " (held off)" : "");
    }
}

static bool on_slice(mww_engine_t *e, const uint16_t *values, micro_wake_hit_t *hit)
{
    mww_quantize_slice(values, MWW_FEATURE_SIZE, e->slice);
    mww_decider_t *deciders[MWW_SLOT_COUNT];
    mww_event_t ev[MWW_SLOT_COUNT];
    bool run[MWW_SLOT_COUNT];
    uint8_t prob[MWW_SLOT_COUNT];
    for (int i = 0; i < e->slot_count; i++) {
        mww_slot_t *s = &e->slots[i];
        run[i] = slot_run(s, e->slice, &prob[i]);
        mww_decider_slice(&s->decider, run[i], prob[i]);
        deciders[i] = &s->decider;
    }
    int won = mww_deciders_check(deciders, (size_t)e->slot_count, ev);
    for (int i = 0; i < e->slot_count; i++) {
        mww_slot_t *s = &e->slots[i];
        int avg = mww_prob_milli(ev[i].avg);
        int peak = mww_prob_milli(ev[i].max);
        int prob = mww_prob_milli(ev[i].latest);
        s->last_prob_milli = prob;
        s->last_peak_milli = peak;
        s->last_avg_milli = avg;
        if (avg > s->feed_avg_milli || (avg == s->feed_avg_milli && peak > s->feed_peak_milli)) {
            s->feed_prob_milli = prob;
            s->feed_peak_milli = peak;
            s->feed_avg_milli = avg;
        }
    }
    if (won >= 0) {
        const mww_slot_t *s = &e->slots[won];
        ESP_LOGI(TAG, "wake word \"%s\": prob %d/1000, window avg %d/1000 (max %d) over %d > cutoff %d/1000",
                 s->name, mww_prob_milli(ev[won].latest), mww_prob_milli(ev[won].avg), mww_prob_milli(ev[won].max),
                 s->decider.window, mww_prob_milli(ev[won].cutoff));
        if (hit != NULL) {
            hit->name = s->name;
            hit->prob_milli = mww_prob_milli(ev[won].latest);
            hit->peak_milli = mww_prob_milli(ev[won].max);
            hit->avg_milli = mww_prob_milli(ev[won].avg);
            hit->cutoff_milli = mww_prob_milli(ev[won].cutoff);
            hit->window = s->decider.window;
        }
        for (int i = 0; i < e->slot_count; i++) {
            mww_diag_init(&e->slots[i].diag);
        }
        return true;
    }
    for (int i = 0; i < e->slot_count; i++) {
        if (run[i]) {
            slot_log_score(&e->slots[i], prob[i], &ev[i]);
        }
    }
    return false;
}

bool micro_wake_feed(const int16_t *pcm, size_t n, micro_wake_hit_t *hit)
{
    if (!s_ready || pcm == NULL) {
        return false;
    }
    mww_engine_t *e = s_eng;
    bool detected = false;
    for (int i = 0; i < e->slot_count; i++) {
        e->slots[i].feed_prob_milli = 0;
        e->slots[i].feed_peak_milli = 0;
        e->slots[i].feed_avg_milli = 0;
    }
    while (n > 0) {
        size_t read = 0;
        struct FrontendOutput out = FrontendProcessSamples(&e->frontend, pcm, n, &read);
        if (read > n) {
            read = n;
        }
        pcm += read;
        n -= read;
        if (out.size == MWW_FEATURE_SIZE && out.values != NULL && on_slice(e, out.values, hit)) {
            detected = true;
        }
        if (read == 0 && out.size == 0) {
            break;
        }
    }
#if CONFIG_GROKY_AUDIO_DIAG
    int64_t now = esp_timer_get_time();
    if (now - e->alive_us >= MWW_ALIVE_INTERVAL_US) {
        for (int i = 0; i < e->slot_count; i++) {
            mww_slot_t *s = &e->slots[i];
            ESP_LOGI(TAG, "\"%s\": %u inferences, peak %d/1000, last invoke %d us", s->name, (unsigned)s->inferences,
                     mww_prob_milli(s->alive_peak), (int)s->invoke_us);
            s->inferences = 0;
            s->alive_peak = 0;
        }
        e->alive_us = now;
    }
#endif
    return detected;
}
