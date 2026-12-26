#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MWW_WAKE_WORD_MAX 48
#define MWW_MODEL_FILE_MAX 64
#define MWW_MANIFEST_ARENA_MIN 8192
#define MWW_MANIFEST_ARENA_MAX 262144

typedef struct {
    char wake_word[MWW_WAKE_WORD_MAX];
    char model_file[MWW_MODEL_FILE_MAX];
    int probability_cutoff_milli;
    int sliding_window_size;
    int tensor_arena_size;
    int feature_step_size;
    int version;
} mww_manifest_t;

bool mww_manifest_parse(const char *json, size_t len, mww_manifest_t *out);
bool mww_manifest_model_matches(const mww_manifest_t *m, const char *tflite_name);

#ifdef __cplusplus
}
#endif
