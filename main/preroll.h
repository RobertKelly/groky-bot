#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Pre-roll ring for mic audio. The wake task writes every AFE frame here,
 * so speech said right after (or over) "hey grok" is still available when
 * the uplink opens. Pure C: the host tests compile this file. */

typedef struct {
    int16_t *buf;
    size_t cap;
    size_t head;  /* next write index */
    size_t count; /* valid samples, at most cap */
} preroll_t;

void preroll_init(preroll_t *ring, int16_t *buf, size_t cap);
void preroll_reset(preroll_t *ring);
/* Keeps the newest cap samples. Older samples are overwritten. */
void preroll_write(preroll_t *ring, const int16_t *pcm, size_t n);
/* Copies the newest min(want, count, out_cap) samples, oldest first.
 * Returns how many were copied. The ring is not changed. */
size_t preroll_tail(const preroll_t *ring, size_t want, int16_t *out, size_t out_cap);

/* Start of the latest speech burst, in samples written to the ring.
 *
 * MultiNet reports "hey grok" only once the whole utterance has ended, so
 * for "hey grok, what time is it" in one breath it fires ~1.1 s after
 * speech began, when the question is already over. A fixed 240 ms
 * pre-roll would hold only the quiet after it. The wake pre-roll
 * reaches back to the burst onset instead. Fed once per AFE frame with the
 * AFE VAD state, in step with preroll_write. */
typedef struct {
    uint64_t total;      /* samples fed so far */
    uint64_t onset;      /* first sample of the latest burst */
    uint64_t speech_end; /* sample after the last speech frame */
    uint64_t silence;    /* silence samples since the last speech frame */
    bool in_speech;
    bool have;           /* a burst has been seen */
} preroll_onset_t;

void preroll_onset_init(preroll_onset_t *o);
/* gap_samples: a pause shorter than this keeps the burst going, so the
 * comma in "hey grok, what time is it" does not split it. */
void preroll_onset_feed(preroll_onset_t *o, size_t n, bool vad_speech, size_t gap_samples);
/* Samples of pre-roll to take at a wake: the burst from its onset (less
 * lead_samples, as VAD flags speech late) to its last speech frame, capped
 * at max_samples, plus the quiet since then. At least min_samples. A burst
 * that ended more than stale_samples ago did not wake us: min_samples.
 * So the result is at most max_samples + stale_samples. */
size_t preroll_onset_want(const preroll_onset_t *o, size_t min_samples, size_t lead_samples,
                          size_t max_samples, size_t stale_samples);

/* Copies want samples that end skip_newest samples before the newest one,
 * oldest first (clipped to what the ring holds and out_cap). Returns how
 * many were copied. preroll_range(r, 0, n, ...) is preroll_tail(r, n, ...). */
size_t preroll_range(const preroll_t *ring, size_t skip_newest, size_t want, int16_t *out, size_t out_cap);

/* What to send when "hey grok" is matched.
 *
 * MultiNet matches the phrase some time after it ends. With server_vad
 * ending a turn after CONVO_VAD_SILENCE_MS (500 ms), sending that quiet
 * would commit "hey grok" plus a natural pause on its own and lose the
 * request said right after. When only the wake phrase was said
 * (its span is at most phrase_max) and the person is not talking at the
 * match, the plan sends the phrase with keep_quiet of the quiet after it
 * and holds the uplink (wake_hold_*) until they speak again. A one-breath
 * "hey grok, what time is it", or speech still going at the match, goes up
 * exactly as before. */
typedef struct {
    size_t send;  /* samples to send now */
    size_t skip;  /* newest samples left out (the quiet after the phrase) */
    bool hold;    /* hold live frames until speech (wake_hold_start) */
} preroll_wake_plan_t;

preroll_wake_plan_t preroll_wake_plan(const preroll_onset_t *o, size_t min_samples, size_t lead_samples,
                                      size_t max_samples, size_t stale_samples, size_t phrase_max,
                                      size_t talking_gap, size_t keep_quiet);

/* Holds live frames after a wake phrase until the person speaks, so
 * server_vad never sees the pause after "hey grok" as the end of a turn.
 * The held frames stay in the pre-roll ring; on the first speech frame the
 * last lead samples of them go up with it (the VAD flags speech late).
 * After max_samples with no speech the hold ends and frames flow as
 * before, so a bare "hey grok" still ends as a turn of its own. */
typedef struct {
    bool active;
    size_t held;
    size_t max;
} wake_hold_t;

void wake_hold_start(wake_hold_t *h, size_t max_samples);
void wake_hold_cancel(wake_hold_t *h);
/* One frame of n samples, already written to the pre-roll ring. Returns how
 * many of the newest ring samples to send now (0: hold this frame). When no
 * hold is active it returns n, the frame itself. */
size_t wake_hold_feed(wake_hold_t *h, size_t n, bool vad_speech, size_t lead_samples);

/* Echo guard catch-up. The guard (barge.c) drops mic frames while the end
 * of a reply drains and for BARGE_TAIL_MS after the speaker stops, tuned on
 * measured self-triggering, so someone answering at once would lose their
 * first second. The guard stays as it is; when it ends with the person
 * mid-speech, the speech run they had going inside the guard goes up too,
 * but never anything from while the speaker was still playing. */
typedef struct {
    bool was_guarded;
    size_t quiet_dropped; /* guarded samples since the speaker went quiet */
    size_t speech_run;    /* trailing guarded speech, samples */
} echo_catch_t;

void echo_catch_init(echo_catch_t *c);
/* One frame of n samples, already written to the pre-roll ring. Returns how
 * many of the newest ring samples to send (0: drop this frame, it is
 * guarded). Outside the guard that is n, plus a catch-up when the guard
 * just ended on speech. */
size_t echo_catch_feed(echo_catch_t *c, size_t n, bool guarded, bool speaker_busy, bool vad_speech,
                       size_t lead_samples);
