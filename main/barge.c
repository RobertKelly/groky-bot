#include "barge.h"

#include <string.h>

void barge_reset(barge_t *b, int64_t now_us)
{
    if (b == 0) {
        return;
    }
    b->armed_at_us = now_us + (int64_t)BARGE_ARM_MS * 1000;
    b->run_ms = 0;
    b->gap_ms = 0;
    b->run_start_us = 0;
    b->last_qual_us = 0;
    b->talk_ms = 0;
    b->skip_tail = false;
    b->echo_est = 0;
    b->echo_est_us = 0;
    b->echo_listen_until_us = 0;
}

int barge_ref_track(barge_t *b, int64_t now_us, int frame_ms, int ref_rms)
{
    if (b == 0) {
        return ref_rms;
    }
    if (ref_rms < 0) {
        ref_rms = 0;
    }
    if (ref_rms >= b->ref_hold) {
        b->ref_hold = ref_rms;
        b->ref_hold_us = now_us;
    } else if (now_us - b->ref_hold_us > (int64_t)BARGE_REF_HOLD_MS * 1000 && frame_ms > 0) {
        /* First-order decay toward the live level. */
        int64_t drop = (int64_t)(b->ref_hold - ref_rms) * frame_ms / BARGE_REF_DECAY_MS;
        if (drop < 1) {
            drop = 1;
        }
        b->ref_hold -= (int)drop;
        if (b->ref_hold < ref_rms) {
            b->ref_hold = ref_rms;
        }
    }
    return b->ref_hold;
}

void barge_note_playback(barge_t *b, int64_t now_us, bool busy, int drain_ms)
{
    if (b == 0) {
        return;
    }
    if (busy) {
        if (drain_ms >= 0 && drain_ms <= BARGE_DRAIN_BLOCK_MS && !b->skip_tail) {
            b->blocked_until_us = now_us + (int64_t)BARGE_TAIL_MS * 1000;
        }
    } else if (b->was_busy) {
        b->echo_listen_until_us = now_us + (int64_t)BARGE_ECHO_LISTEN_MS * 1000;
        if (b->skip_tail) {
            b->blocked_until_us = 0;
        } else {
            b->blocked_until_us = now_us + (int64_t)BARGE_TAIL_MS * 1000;
        }
        b->skip_tail = false;
    }
    b->was_busy = busy;
}

bool barge_echo_guard(const barge_t *b, int64_t now_us)
{
    return b != 0 && now_us < b->blocked_until_us;
}

bool barge_echo_listen(const barge_t *b, int64_t now_us)
{
    return b != 0 && now_us < b->echo_listen_until_us;
}

void barge_skip_tail(barge_t *b)
{
    if (b == 0) {
        return;
    }
    b->skip_tail = true;
    b->blocked_until_us = 0;
}

int barge_keep_ms(const barge_t *b, int cap_ms)
{
    if (b == 0 || cap_ms <= 0) {
        return 0;
    }
    int span = b->fired_span_ms > b->fired_run_ms ? b->fired_span_ms : b->fired_run_ms;
    int keep = span + BARGE_LEAD_MS;
    return keep < cap_ms ? keep : cap_ms;
}

static bool echo_like(int mic_rms, int ref_rms)
{
    if (ref_rms < BARGE_REF_QUIET_RMS) {
        return mic_rms < BARGE_FLOOR_RMS;
    }
    return (int64_t)mic_rms * 100 <= (int64_t)ref_rms * BARGE_ECHO_LIKE_X100;
}

static void echo_track(barge_t *b, int64_t now_us, int frame_ms, int mic_rms, int ref_rms)
{
    if (mic_rms < 0) {
        mic_rms = 0;
    }
    if (b->run_ms == 0 && echo_like(mic_rms, ref_rms)) {
        if (mic_rms >= b->echo_est) {
            b->echo_est = mic_rms;
            b->echo_est_us = now_us;
        } else if (now_us - b->echo_est_us > (int64_t)BARGE_REF_HOLD_MS * 1000 && frame_ms > 0) {
            int64_t drop = (int64_t)(b->echo_est - mic_rms) * frame_ms / BARGE_REF_DECAY_MS;
            if (drop < 1) {
                drop = 1;
            }
            b->echo_est -= (int)drop;
            if (b->echo_est < mic_rms) {
                b->echo_est = mic_rms;
            }
        }
    }
}

static bool loud_enough(const barge_t *b, int mic_rms, int ref_rms)
{
    if (mic_rms < BARGE_FLOOR_RMS) {
        return false;
    }
    if (ref_rms < 0) {
        ref_rms = 0;
    }
    if (ref_rms >= BARGE_REF_QUIET_RMS &&
        (int64_t)mic_rms * 100 < (int64_t)ref_rms * BARGE_REF_RATIO_X100) {
        return false;
    }
    if (b->echo_est > 0 && (int64_t)mic_rms * 100 < (int64_t)b->echo_est * BARGE_ECHO_MARGIN_X100) {
        return false;
    }
    return true;
}

static bool cooling(const barge_t *b, int64_t now_us)
{
    return b->last_fire_us != 0 && now_us - b->last_fire_us < (int64_t)BARGE_COOLDOWN_MS * 1000;
}

static void fire(barge_t *b, int64_t now_us)
{
    b->last_fire_us = now_us != 0 ? now_us : 1;
    b->fired_run_ms = b->run_ms;
    b->fired_span_ms = b->run_start_us != 0 ? (int)((now_us - b->run_start_us) / 1000) : b->run_ms;
    if (b->fired_span_ms < b->run_ms) {
        b->fired_span_ms = b->run_ms;
    }
    b->skip_tail = true;
    b->echo_listen_until_us = now_us + (int64_t)BARGE_ECHO_LISTEN_MS * 1000;
    b->run_ms = 0;
    b->gap_ms = 0;
    b->run_start_us = 0;
}

bool barge_feed(barge_t *b, int64_t now_us, int frame_ms, bool vad_speech, int mic_rms, int ref_rms)
{
    if (b == 0 || frame_ms <= 0) {
        return false;
    }
    int held = barge_ref_track(b, now_us, frame_ms, ref_rms);
    bool arming = now_us < b->armed_at_us;
    echo_track(b, now_us, frame_ms, mic_rms, held);
    if (arming || barge_echo_guard(b, now_us)) {
        b->run_ms = 0;
        b->gap_ms = 0;
        b->run_start_us = 0;
        return false;
    }
    if (vad_speech && loud_enough(b, mic_rms, held)) {
        if (b->run_ms == 0) {
            /* This frame ends at now_us: the run began a frame earlier. */
            b->run_start_us = now_us - (int64_t)frame_ms * 1000;
        }
        b->run_ms += frame_ms;
        b->gap_ms = 0;
        b->last_qual_us = now_us != 0 ? now_us : 1;
    } else {
        b->gap_ms += frame_ms;
        if (b->gap_ms > BARGE_GAP_MS) {
            b->run_ms = 0;
            b->gap_ms = 0;
            b->run_start_us = 0;
        }
    }
    if (cooling(b, now_us)) {
        return false;
    }
    if (b->run_ms < BARGE_HOLD_MS) {
        return false;
    }
    fire(b, now_us);
    return true;
}

bool barge_server_speech(barge_t *b, int64_t now_us)
{
    if (b == 0 || now_us < b->armed_at_us || cooling(b, now_us)) {
        return false;
    }
    if (b->run_ms < BARGE_SERVER_RUN_MS) {
        /* The device heard nothing of the person: the server's VAD caught
         * Groky's own voice. */
        return false;
    }
    fire(b, now_us);
    return true;
}

bool barge_heard_person(const barge_t *b, int64_t now_us)
{
    return b != 0 && b->last_qual_us != 0 && b->last_qual_us == (now_us != 0 ? now_us : 1);
}

bool barge_person_confirmed(const barge_t *b, int64_t now_us)
{
    return barge_heard_person(b, now_us) && b->run_ms >= BARGE_SERVER_RUN_MS;
}

bool barge_user_speech(barge_t *b, int64_t now_us, int frame_ms, bool vad_speech, bool guard, bool busy, bool echo_tail,
                       int mic_rms, int ref_rms)
{
    if (b == 0) {
        return false;
    }
    int held = barge_ref_track(b, now_us, frame_ms, ref_rms);
    echo_track(b, now_us, frame_ms, mic_rms, held);
    if (!vad_speech || guard || echo_tail) {
        b->talk_ms = 0;
        return false;
    }
    if (!busy) {
        b->talk_ms = 0;
        if (barge_echo_listen(b, now_us) && !loud_enough(b, mic_rms, held)) {
            return false;
        }
        return true;
    }
    if (frame_ms <= 0 || !loud_enough(b, mic_rms, held)) {
        b->talk_ms = 0;
        return false;
    }
    b->talk_ms += frame_ms;
    return b->talk_ms >= BARGE_SERVER_RUN_MS;
}

int barge_hush_frame(barge_hush_t *h, bool want, size_t n, size_t dma_samples)
{
    if (h == 0) {
        return want ? BARGE_HUSH_SILENT : BARGE_HUSH_PLAY;
    }
    if (want) {
        int out = BARGE_HUSH_SILENT;
        if (!h->on) {
            h->on = true;
            h->quiet = 0;
            out |= BARGE_HUSH_START;
        }
        h->quiet += n;
        return out;
    }
    if (!h->on) {
        return BARGE_HUSH_PLAY;
    }
    if (h->quiet >= dma_samples) {
        h->on = false;
        h->quiet = 0;
        return BARGE_HUSH_END;
    }
    h->quiet += n;
    return BARGE_HUSH_SILENT;
}

void barge_gain_ramp(int16_t *pcm, size_t n, int *gain_q15, int target_q15)
{
    if (gain_q15 == 0) {
        return;
    }
    if (target_q15 < 0) {
        target_q15 = 0;
    }
    if (target_q15 > BARGE_GAIN_FULL_Q15) {
        target_q15 = BARGE_GAIN_FULL_Q15;
    }
    int from = *gain_q15;
    if (from < 0 || from > BARGE_GAIN_FULL_Q15) {
        from = BARGE_GAIN_FULL_Q15;
    }
    *gain_q15 = target_q15;
    if (pcm == 0 || n == 0 || (from == BARGE_GAIN_FULL_Q15 && target_q15 == BARGE_GAIN_FULL_Q15)) {
        return;
    }
    for (size_t i = 0; i < n; i++) {
        int64_t g = (int64_t)from + ((int64_t)(target_q15 - from) * (int64_t)(i + 1)) / (int64_t)n;
        int32_t s = (int32_t)(((int64_t)pcm[i] * g) / BARGE_GAIN_FULL_Q15);
        if (s > 32767) {
            s = 32767;
        } else if (s < -32768) {
            s = -32768;
        }
        pcm[i] = (int16_t)s;
    }
}

bool barge_uplink_guard(bool duplex, bool audible, bool busy, bool echo_tail)
{
    if (!duplex) {
        return echo_tail || audible;
    }
    /* Full duplex: the echo-cancelled mic goes up for the whole reply,
     * hushed or not. Only the tail after it (the speaker has stopped, the
     * AEC reference is silent, the room still rings) is held back, and
     * echo_catch sends it after all if the person was already talking. */
    return echo_tail && !busy;
}

int barge_rms(const int16_t *pcm, size_t n)
{
    if (pcm == 0 || n == 0) {
        return 0;
    }
    uint64_t sum = 0;
    for (size_t i = 0; i < n; i++) {
        int32_t s = pcm[i];
        sum += (uint64_t)(s * s);
    }
    uint64_t mean = sum / n;
    /* Integer square root. */
    uint64_t x = mean;
    uint64_t y = (x + 1) / 2;
    if (x == 0) {
        return 0;
    }
    while (y < x) {
        x = y;
        y = (x + mean / x) / 2;
    }
    return (int)x;
}

int barge_slot_rms(const int16_t *pcm, size_t frames, int slots, int slot)
{
    if (pcm == 0 || frames == 0 || slots <= 0 || slot < 0 || slot >= slots) {
        return 0;
    }
    uint64_t sum = 0;
    for (size_t i = 0; i < frames; i++) {
        int32_t s = pcm[i * (size_t)slots + (size_t)slot];
        sum += (uint64_t)(s * s);
    }
    uint64_t mean = sum / frames;
    if (mean == 0) {
        return 0;
    }
    uint64_t x = mean;
    uint64_t y = (x + 1) / 2;
    while (y < x) {
        x = y;
        y = (x + mean / x) / 2;
    }
    return (int)x;
}

bool barge_echo_resp_keep(barge_echo_resp_t *e, const char *resp_id, bool reply_live)
{
    if (e == 0 || !reply_live || resp_id == 0 || resp_id[0] == '\0' || strlen(resp_id) >= sizeof(e->id)) {
        return false;
    }
    memcpy(e->id, resp_id, strlen(resp_id) + 1);
    return true;
}

bool barge_echo_resp_event(barge_echo_resp_t *e, const char *event, const char *resp_id)
{
    if (e == 0 || e->id[0] == '\0' || resp_id == 0 || strcmp(resp_id, e->id) != 0) {
        return false;
    }
    if (event != 0 && strcmp(event, "response.done") == 0) {
        e->id[0] = '\0';
    }
    return true;
}
