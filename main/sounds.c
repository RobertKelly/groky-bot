#include "sounds.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_memory_utils.h"

#include "audio_pipeline.h"
#include "internal_call.h"

static const char *TAG = "sounds";

#define RATE 16000

extern const uint8_t wake_adpcm_start[] asm("_binary_wake_adpcm_start");
extern const uint8_t wake_adpcm_end[] asm("_binary_wake_adpcm_end");
extern const uint8_t done_adpcm_start[] asm("_binary_done_adpcm_start");
extern const uint8_t done_adpcm_end[] asm("_binary_done_adpcm_end");
extern const uint8_t error_adpcm_start[] asm("_binary_error_adpcm_start");
extern const uint8_t error_adpcm_end[] asm("_binary_error_adpcm_end");
extern const uint8_t timer_adpcm_start[] asm("_binary_timer_adpcm_start");
extern const uint8_t timer_adpcm_end[] asm("_binary_timer_adpcm_end");
extern const uint8_t offline_adpcm_start[] asm("_binary_offline_adpcm_start");
extern const uint8_t offline_adpcm_end[] asm("_binary_offline_adpcm_end");
extern const uint8_t setup_adpcm_start[] asm("_binary_setup_adpcm_start");
extern const uint8_t setup_adpcm_end[] asm("_binary_setup_adpcm_end");
extern const uint8_t updating_adpcm_start[] asm("_binary_updating_adpcm_start");
extern const uint8_t updating_adpcm_end[] asm("_binary_updating_adpcm_end");

static const uint8_t *embedded(const char *name, size_t *length)
{
    struct {
        const char *name;
        const uint8_t *start;
        const uint8_t *end;
    } table[] = {
        {"wake", wake_adpcm_start, wake_adpcm_end},
        {"done", done_adpcm_start, done_adpcm_end},
        {"error", error_adpcm_start, error_adpcm_end},
        {"timer", timer_adpcm_start, timer_adpcm_end},
        {"offline", offline_adpcm_start, offline_adpcm_end},
        {"setup", setup_adpcm_start, setup_adpcm_end},
        {"updating", updating_adpcm_start, updating_adpcm_end},
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        if (strcmp(table[i].name, name) == 0) {
            *length = (size_t)(table[i].end - table[i].start);
            return table[i].start;
        }
    }
    return NULL;
}

static const int16_t STEP[] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
};
static const int INDEX[] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

static void play_blob(const uint8_t *data, size_t length)
{
    if (data == NULL || length < 10 || memcmp(data, "ADPC", 4) != 0) {
        return;
    }
    uint16_t samples = 0;
    memcpy(&samples, data + 8, 2);
    const uint8_t *nibbles = data + 10;
    size_t packed = length - 10;
    int predictor = 0;
    int index = 0;
    int16_t *pcm = malloc(sizeof(int16_t) * samples);
    if (pcm == NULL) {
        return;
    }
    uint32_t out = 0;
    for (size_t i = 0; i < packed && out < samples; i++) {
        for (int shift = 0; shift <= 4 && out < samples; shift += 4) {
            int code = (nibbles[i] >> shift) & 0x0F;
            int step = STEP[index];
            int delta = step >> 3;
            if (code & 4) {
                delta += step;
            }
            if (code & 2) {
                delta += step >> 1;
            }
            if (code & 1) {
                delta += step >> 2;
            }
            predictor += (code & 8) ? -delta : delta;
            if (predictor > 32767) {
                predictor = 32767;
            }
            if (predictor < -32768) {
                predictor = -32768;
            }
            index += INDEX[code];
            if (index < 0) {
                index = 0;
            }
            if (index > 88) {
                index = 88;
            }
            pcm[out++] = (int16_t)predictor;
        }
    }
    (void)audio_pipeline_write(pcm, out, 3000);
    free(pcm);
}

static void play_miss(void)
{
    enum { N = 2400 };
    static int16_t pcm[N];
    for (int i = 0; i < N; i++) {
        int step = i < N / 2 ? 9 : 12;
        int amp = 700 - (i * 500) / N;
        pcm[i] = (int16_t)(((i / step) & 1) ? amp : -amp);
    }
    (void)audio_pipeline_write(pcm, N, 1000);
}

typedef struct {
    const char *name;
    const char *why;
} sound_job_t;

static void play_why_here(const char *name, const char *why);

static esp_err_t play_why_job(void *arg)
{
    sound_job_t *job = arg;
    play_why_here(job->name, job->why);
    return ESP_OK;
}

void sounds_play_why(const char *name, const char *why)
{
    int probe = 0;
    sound_job_t job;
    if (name == NULL) {
        return;
    }
    if (!esp_ptr_internal(&probe)) {
        job.name = name;
        job.why = why;
        if (run_on_internal_stack(play_why_job, &job) == ESP_OK) {
            return;
        }
    }
    play_why_here(name, why);
}

static void play_why_here(const char *name, const char *why)
{
    if (name == NULL) {
        return;
    }
    if (strcmp(name, "miss") == 0) {
        if (why != NULL && why[0] != '\0') {
            ESP_LOGI(TAG, "sound %s: %s", name, why);
        } else {
            ESP_LOGI(TAG, "sound %s", name);
        }
        play_miss();
        return;
    }
    if (why != NULL && why[0] != '\0') {
        ESP_LOGI(TAG, "sound %s: %s", name, why);
    } else {
        ESP_LOGI(TAG, "sound %s", name);
    }
    char path[64];
    snprintf(path, sizeof(path), "/storage/sounds/%s.adpcm", name);
    FILE *file = fopen(path, "rb");
    if (file != NULL) {
        if (fseek(file, 0, SEEK_END) == 0) {
            long size = ftell(file);
            if (size > 10 && size < 256 * 1024 && fseek(file, 0, SEEK_SET) == 0) {
                uint8_t *buf = malloc((size_t)size);
                if (buf != NULL && fread(buf, 1, (size_t)size, file) == (size_t)size) {
                    fclose(file);
                    play_blob(buf, (size_t)size);
                    free(buf);
                    return;
                }
                free(buf);
            }
        }
        fclose(file);
    }
    size_t length = 0;
    const uint8_t *blob = embedded(name, &length);
    if (blob == NULL) {
        ESP_LOGW(TAG, "no sound %s", name);
        return;
    }
    play_blob(blob, length);
}

void sounds_play(const char *name)
{
    sounds_play_why(name, NULL);
}
