#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* microWakeWord (v2 manifest format) decision rules, matching ESPHome's micro_wake_word
 * (2024.7.0 and later). Pure C: the host tests compile this file.
 *
 * The frontend makes one 40-channel feature slice every 10 ms. Slices are
 * scaled into the model's int8 input, collected stride at a time (the
 * model's input is [1, stride, 40]), and each inference gives one uint8
 * probability. The last window_size probabilities are averaged and compared
 * with the cutoff. */

#define MWW_FEATURE_SIZE 40
#define MWW_STEP_MS 10
#define MWW_WINDOW_MAX 16
#define MWW_STRIDE_MAX 8
/* ESPHome MIN_SLICES_BEFORE_DETECTION: after a reset (start, session end,
 * mute) the streaming state is cold, so no detection for 1 s of slices. */
#define MWW_WARMUP_SLICES 100

/* One frontend value (about 0..670) to the model input. ESPHome's integer
 * form of ((value / 25.6) / 26.0) * 256 - 128, rounded, clamped to int8. */
int8_t mww_quantize(uint16_t value);
void mww_quantize_slice(const uint16_t *values, size_t n, int8_t *out);

/* Probability cutoff in thousandths to the uint8 scale the model reports.
 * ESPHome stores int(cutoff * 255): 530 gives 135. */
uint8_t mww_cutoff_u8(int cutoff_milli);
/* uint8 probability to thousandths (255 is 1000). */
int mww_prob_milli(unsigned prob_u8);

/* Fills the model input one slice at a time. */
typedef struct {
    int stride; /* slices per inference: input dims[1] */
    int step;   /* next row to fill */
} mww_stride_t;

/* Returns false when stride is outside 1..MWW_STRIDE_MAX. */
bool mww_stride_init(mww_stride_t *s, int stride);
void mww_stride_reset(mww_stride_t *s);
/* Copies the slice into row step of input (stride * MWW_FEATURE_SIZE
 * bytes). True when all stride rows are new and the model should run. */
bool mww_stride_push(mww_stride_t *s, int8_t *input, const int8_t slice[MWW_FEATURE_SIZE]);

typedef struct {
    uint8_t probs[MWW_WINDOW_MAX];
    int window;    /* sliding window size */
    int last;      /* index of the newest probability */
    uint8_t cutoff;
    int ignore;    /* below 0: slices left before a detection may fire */
    int cooldown;  /* slices to ignore after a detection */
    bool fresh;    /* a probability arrived since the last check */
} mww_decider_t;

typedef struct {
    bool detected;
    uint8_t latest; /* newest probability */
    uint8_t max;    /* highest in the window */
    uint8_t avg;    /* window sum / window size */
    uint8_t cutoff;
    uint32_t sum;
} mww_event_t;

/* window is clamped to 1..MWW_WINDOW_MAX. cooldown_ms is rounded up to
 * whole slices and is never shorter than MWW_WARMUP_SLICES. Starts reset. */
void mww_decider_init(mww_decider_t *d, int cutoff_milli, int window, int cooldown_ms);
/* Clears the window and holds detections off for MWW_WARMUP_SLICES. */
void mww_decider_reset(mww_decider_t *d);
/* Once per feature slice. invoked: the model ran on this slice and gave
 * prob. As in ESPHome, the hold-off only counts down while the newest
 * probability is under the cutoff, so a word still being heard after a
 * detection cannot fire it again. */
void mww_decider_slice(mww_decider_t *d, bool invoked, uint8_t prob);
/* After each slice. Fills ev (when not NULL) and returns true when the
 * wake word is detected: sum > cutoff * window, held off while ignore < 0.
 * A detection clears the window and starts the cooldown. */
bool mww_decider_check(mww_decider_t *d, mww_event_t *ev);
void mww_decider_hold(mww_decider_t *d);
int mww_deciders_check(mww_decider_t *const *d, size_t n, mww_event_t *ev);

typedef enum {
    MWW_GATE_PAUSE = 0,
    MWW_GATE_LISTEN,
    MWW_GATE_WAKE,
} mww_gate_t;

mww_gate_t mww_gate(bool muted, bool session_busy, bool followup);
bool mww_gate_resets(mww_gate_t prev, mww_gate_t now);

/* Rate-limited probability logging for field tuning. Tracks the peaks
 * since the last line; a line is due when the peak reached floor and at
 * least interval_ms passed since the last one. */
typedef struct {
    uint32_t last_ms;
    bool logged; /* a line was printed before: last_ms is valid */
    bool spent;  /* the peaks were printed: start new ones */
    uint8_t peak;
    uint8_t peak_avg;
} mww_diag_t;

void mww_diag_init(mww_diag_t *g);
/* Notes one inference. Returns true when a line is due; peak and peak_avg
 * then hold the peaks to print, and the next call starts new ones. */
bool mww_diag_note(mww_diag_t *g, uint32_t now_ms, uint8_t prob, uint8_t avg, uint8_t floor, uint32_t interval_ms);

#ifdef __cplusplus
}
#endif
