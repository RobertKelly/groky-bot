#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Barge-in detector. Pure C so the host tests compile it.
 *
 * Runs on the AFE output (after AEC) while Groky is speaking. It fires
 * only when all of these hold:
 *  - the AEC has had BARGE_ARM_MS to converge since playback started,
 *  - the AFE VAD says speech,
 *  - the AEC output is above an absolute floor, and
 *  - the AEC output is loud relative to what the speaker is playing, so
 *    residual echo of Groky's own voice does not count,
 * for BARGE_HOLD_MS of speech, with dropouts up to BARGE_GAP_MS tolerated.
 * After a fire it waits BARGE_COOLDOWN_MS.
 *
 * The speaker level drops to about 0 between words and at sentence ends
 * while the room and the AEC still carry the echo, so an instantaneous
 * reference would let that echo through. So:
 *  - the reference is peak-held for BARGE_REF_HOLD_MS, then decays with a
 *    BARGE_REF_DECAY_MS time constant;
 *  - nothing fires while the last BARGE_DRAIN_BLOCK_MS of a finished reply
 *    drains, nor for BARGE_TAIL_MS after the speaker goes quiet (the TX
 *    DMA still plays about 90 ms, and the room rings);
 *  - a fire keeps only the speech that qualified (the run, plus
 *    BARGE_LEAD_MS), not the whole CONVO_BARGE_PREROLL_MS, which held the
 *    Groky's own words.
 *
 * wake-duplex-barge:
 *  - the kept run is the span from its first qualifying frame to the fire,
 *    gaps included. Counting only the qualifying frames (run_ms) cut the
 *    first word whenever the run had a dropout in it;
 *  - BARGE_LEAD_MS covers the AFE VAD onset lag (vad_min_speech_ms, 128 ms
 *    by default, plus one frame). At 64 ms the first syllable was lost.
 *
 * barge-stop (the duck was not a stop: the reply played on at -12 dB until
 * the 300 ms hold, about 540-600 ms after the person started):
 *  - BARGE_HOLD_MS of qualifying run confirms the person: the DAC is muted
 *    at once, the reply is flushed and cancelled on the server and never
 *    resumes. That is the AFE VAD onset (128 ms) plus six 32 ms frames,
 *    about 320-350 ms after the first word;
 *  - the server's VAD hearing speech confirms it too, when the device's
 *    current run has reached BARGE_SERVER_RUN_MS (barge_server_speech). */

#define BARGE_ARM_MS 2500
/* barge-stop: run that confirms the stop. */
#define BARGE_HOLD_MS 192
#define BARGE_GAP_MS 64
#define BARGE_FLOOR_RMS 180
#define BARGE_REF_RATIO_X100 20
#define BARGE_ECHO_LIKE_X100 22
#define BARGE_ECHO_MARGIN_X100 180
#define BARGE_REF_QUIET_RMS 80
#define BARGE_COOLDOWN_MS 1500
#define BARGE_REF_HOLD_MS 400
#define BARGE_REF_DECAY_MS 200
#define BARGE_DRAIN_BLOCK_MS 600
#define BARGE_TAIL_MS 500
#define BARGE_ECHO_LISTEN_MS 2000
/* VAD onset lag (128 ms) plus one 32 ms frame. */
#define BARGE_LEAD_MS 160
#define BARGE_SERVER_RUN_MS 128
/* Q15 speaker gain for barge_gain_ramp. */
#define BARGE_GAIN_FULL_Q15 32768

typedef struct {
    int64_t armed_at_us;
    int64_t last_fire_us;
    int run_ms;
    int gap_ms;
    /* Peak-held speaker reference and when the peak was taken. */
    int ref_hold;
    int64_t ref_hold_us;
    /* Echo guard: no fire, and no uplink, before this time. */
    int64_t blocked_until_us;
    bool was_busy;
    /* The person took the turn (barge-in or wake): no echo tail after this
     * playback stops, or their own words would be cut. */
    bool skip_tail;
    /* Speech run (ms) that made the last fire. */
    int fired_run_ms;
    /* When the current run's first qualifying frame came (0: no run). */
    int64_t run_start_us;
    /* Span (ms) of the run that made the last fire, gaps included. */
    int fired_span_ms;
    /* Last frame that qualified as the person's speech (0: none). */
    int64_t last_qual_us;
    int talk_ms;
    int echo_est;
    int64_t echo_est_us;
    int64_t echo_listen_until_us;
} barge_t;

/* barge-stop: what the audio task does with one playback frame. */
#define BARGE_HUSH_PLAY 0
/* Write silence and leave the ring where it is. */
#define BARGE_HUSH_SILENT 1
/* First hushed frame: also silence the AEC reference line. */
#define BARGE_HUSH_START 2
/* Hush over and the TX DMA holds only silence: unmute, then play. */
#define BARGE_HUSH_END 4

typedef struct {
    bool on;
    /* Silent samples written since the hush began. */
    size_t quiet;
} barge_hush_t;

/* Playback (SPEAKING) started now. */
void barge_reset(barge_t *b, int64_t now_us);
/* One AFE frame. Returns true when the person is talking over Groky. */
bool barge_feed(barge_t *b, int64_t now_us, int frame_ms, bool vad_speech, int mic_rms, int ref_rms);
/* The speaker reference as barge-in sees it: peak-held, then decaying. */
int barge_ref_track(barge_t *b, int64_t now_us, int frame_ms, int ref_rms);
/* Once per AFE frame in every state. busy: reply audio queued or playing.
 * drain_ms: audio left when the reply has finished arriving, else -1. */
void barge_note_playback(barge_t *b, int64_t now_us, bool busy, int drain_ms);
/* Inside the drain block or the tail after playback: the mic is mostly the
 * Groky's own voice. Barge-in does not fire and the uplink drops the frame. */
bool barge_echo_guard(const barge_t *b, int64_t now_us);
bool barge_echo_listen(const barge_t *b, int64_t now_us);
/* The person has the turn now: playback ending is not followed by a tail. */
void barge_skip_tail(barge_t *b);
/* Pre-roll to send after a fire, in ms: the qualifying run plus a lead,
 * capped at cap_ms. */
int barge_keep_ms(const barge_t *b, int cap_ms);
/* barge-stop */
/* The server's VAD heard speech while Groky talks. Fires (returns true,
 * like barge_feed) when the device's current run has reached
 * BARGE_SERVER_RUN_MS; else it is Groky's own echo. */
bool barge_server_speech(barge_t *b, int64_t now_us);
/* The newest frame fed qualified as the person's speech. */
bool barge_heard_person(const barge_t *b, int64_t now_us);
bool barge_person_confirmed(const barge_t *b, int64_t now_us);
bool barge_user_speech(barge_t *b, int64_t now_us, int frame_ms, bool vad_speech, bool guard, bool busy, bool echo_tail,
                       int mic_rms, int ref_rms);
/* Audio task, once per playback frame of n samples. want: hush requested.
 * dma_samples: what the I2S TX DMA queue holds. Returns BARGE_HUSH_* bits.
 * Silence starts on the first frame and lasts until the hush is lifted
 * and dma_samples of silence have gone out, so nothing queued before the
 * hush can play when the DAC is unmuted. */
int barge_hush_frame(barge_hush_t *h, bool want, size_t n, size_t dma_samples);
/* Scales pcm by a Q15 gain that ramps linearly from *gain_q15 to
 * target_q15 across the n samples (no click). *gain_q15 ends at
 * target_q15. A full gain at both ends leaves pcm untouched. */
void barge_gain_ramp(int16_t *pcm, size_t n, int *gain_q15, int target_q15);
/* Mic uplink while Groky plays (full duplex). duplex: the uplink stays
 * open during the reply. audible: reply audio is playing. busy: a reply is
 * queued or playing. echo_tail: barge_echo_guard. Returns true when the
 * frame is held back: without duplex, while the reply is audible and in
 * the echo guard (as before); with duplex, only in the post-reply tail
 * (busy false), where the AEC has no reference for the room ringing. */
bool barge_uplink_guard(bool duplex, bool audible, bool busy, bool echo_tail);
/* Integer RMS of a frame. */
int barge_rms(const int16_t *pcm, size_t n);
int barge_slot_rms(const int16_t *pcm, size_t frames, int slots, int slot);

#define BARGE_RESP_ID_MAX 64

typedef struct {
    char id[BARGE_RESP_ID_MAX];
} barge_echo_resp_t;

bool barge_echo_resp_keep(barge_echo_resp_t *e, const char *resp_id, bool reply_live);
bool barge_echo_resp_event(barge_echo_resp_t *e, const char *event, const char *resp_id);
