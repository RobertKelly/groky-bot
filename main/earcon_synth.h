#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Short synthesized earcons (16 kHz mono PCM16). Pure C, host tested.
 * The earcon task in earcon.c plays them; nothing here touches audio. */

#define EARCON_RATE 16000
#define EARCON_MAX_SAMPLES 4800 /* 300 ms */

typedef enum {
    EARCON_NONE = 0,
    EARCON_TICK,    /* volume step: 12 ms soft click */
    EARCON_RISE,    /* unmute / leave DND: two notes up */
    EARCON_FALL,    /* mute / DND: two notes down */
    EARCON_CONFIRM, /* settings: one short soft note */
    EARCON_TIMER,   /* the "timer" sound from storage or flash */
    EARCON_NOTIFY,  /* a bot has something: soft three-note chime, no words */
    EARCON_COUNT
} earcon_kind_t;

/* Fill out with the earcon at level 0..100 (earcon volume in settings).
 * Returns the sample count, 0 for named sounds and EARCON_NONE. */
int earcon_synth(earcon_kind_t kind, int level, int16_t *out, int max_samples);
/* Peak amplitude for a level. Soft: about -12 dBFS at 100. */
int earcon_peak(int level);

/* Earcons never play into an open capture: no sound
 * while listening. phase is voice_phase_t (1 = listening). */
bool earcon_allowed(int phase, bool capture_open);

typedef struct {
    int64_t last_ms;
} earcon_rate_t;

void earcon_rate_init(earcon_rate_t *r);
/* True (and remembers now) when gap_ms has passed since the last one. */
bool earcon_rate_take(earcon_rate_t *r, int64_t now_ms, int gap_ms);
