/* barge-stop: Groky goes quiet promptly when the person talks over it,
 * stays quiet, and never resumes the interrupted reply.
 *
 * A host model of the playback path, frame by frame, built from the same
 * pure C the firmware runs: barge.c (detector, hush policy, uplink guard),
 * play_ring.c (the reply ring) and aec_ref.c (the AEC reference line). It
 * mirrors audio_pipeline.c (hush_step, audio_pipeline_set_hush, the flush)
 * and wake_word.c (check_barge) and adds the I2S TX DMA queue
 * (AEC_TX_DMA_DESC x AEC_TX_DMA_FRAMES samples) in front of the DAC, so the
 * numbers below are what the speaker plays, not what the ring hands out.
 *
 * Speech onset is T_ON. The AFE VAD reports it VAD_LAG_MS later (esp-sr
 * vad_min_speech_ms, 128 ms by default). */
#include "aec_ref.h"
#include "barge.h"
#include "play_ring.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

#define MS(x) ((int64_t)(x) * 1000)
#define FRAME_MS 32
#define CHUNK (PLAY_RATE_HZ * FRAME_MS / 1000)
#define DMA_SAMPLES (AEC_TX_DMA_DESC * AEC_TX_DMA_FRAMES)
#define REF_DELAY (DMA_SAMPLES - PLAY_RATE_HZ * AEC_REF_MARGIN_MS / 1000)
#define REPLY_MS 10000
#define VAD_LAG_MS 128
#define T_ON 2000
#define SIM_END_MS 6000

/* Reply sample i. Never 0, so any reply audio on the DAC shows. */
static int16_t reply_sample(size_t i)
{
    return (int16_t)(1 + (int)(i % 20000));
}

typedef struct {
    play_ring_t ring;
    int16_t *ring_buf;
    int gate;
    /* audio_pipeline.c */
    bool want;
    barge_hush_t hs;
    bool ref_clear;
    bool dac_muted;
    int ramp;
    aec_ref_t ref;
    int16_t ref_line[REF_DELAY];
    int16_t dma[DMA_SAMPLES];
    size_t dma_at;
    /* wake_word.c */
    barge_t barge;
    /* What the speaker played this frame and the AEC reference fed. */
    int16_t dac[CHUNK];
    int16_t refout[CHUNK];
} sim_t;

static void sim_init(sim_t *s)
{
    memset(s, 0, sizeof(*s));
    size_t n = (size_t)PLAY_RATE_HZ * REPLY_MS / 1000;
    s->ring_buf = calloc(n + CHUNK, sizeof(int16_t));
    play_ring_init(&s->ring, s->ring_buf, n + CHUNK);
    int16_t *src = malloc(n * sizeof(int16_t));
    for (size_t i = 0; i < n; i++) {
        src[i] = reply_sample(i);
    }
    /* The whole reply arrived (the server streams faster than real time). */
    play_ring_write(&s->ring, src, n);
    s->ring.release = 1;
    free(src);
    s->gate = 1;
    s->ramp = BARGE_GAIN_FULL_Q15;
    aec_ref_init(&s->ref, s->ref_line, REF_DELAY, REF_DELAY);
    barge_reset(&s->barge, -MS(BARGE_ARM_MS));
}

static void sim_free(sim_t *s)
{
    free(s->ring_buf);
}

/* audio_pipeline_set_hush */
static void set_hush(sim_t *s, bool on)
{
    s->want = on;
    if (on && !s->hs.on) {
        s->hs.on = true;
        s->hs.quiet = 0;
        s->ref_clear = true;
        s->dac_muted = true;
    }
}

/* audio_pipeline_playback_flush (voice_client_barge_in) */
static void flush(sim_t *s)
{
    play_ring_reset(&s->ring);
    s->gate = 0;
    s->want = false;
}

/* One audio task frame: hush_step, ring fill, ramp, TX DMA, DAC, AEC ref. */
static int audio_frame(sim_t *s)
{
    int16_t mono[CHUNK];
    int out = BARGE_HUSH_PLAY;
    if (s->want || s->hs.on) {
        out = barge_hush_frame(&s->hs, s->want, CHUNK, DMA_SAMPLES);
        if (out & BARGE_HUSH_START) {
            s->dac_muted = true;
        }
        if ((out & BARGE_HUSH_START) || s->ref_clear) {
            aec_ref_clear(&s->ref);
        }
        s->ref_clear = false;
        if (out & BARGE_HUSH_END) {
            s->dac_muted = false;
        }
        if (out & BARGE_HUSH_SILENT) {
            s->ramp = 0;
        }
    }
    if (out & BARGE_HUSH_SILENT) {
        memset(mono, 0, sizeof(mono));
    } else {
        play_ring_fill(&s->ring, mono, CHUNK, s->gate);
    }
    barge_gain_ramp(mono, CHUNK, &s->ramp, BARGE_GAIN_FULL_Q15);
    /* The DMA queue: this frame goes in at the back, the DAC plays the
     * front. The DAC mute acts on what plays now. */
    for (size_t i = 0; i < CHUNK; i++) {
        int16_t front = s->dma[s->dma_at];
        s->dma[s->dma_at] = mono[i];
        s->dma_at = (s->dma_at + 1) % DMA_SAMPLES;
        s->dac[i] = s->dac_muted ? 0 : front;
    }
    memcpy(s->refout, mono, sizeof(mono));
    aec_ref_run(&s->ref, s->refout, CHUNK);
    return out;
}

/* One wake task frame (check_barge). Returns 1 on a fire. */
static int wake_frame(sim_t *s, int t_ms, bool vad, int mic, int ref, bool server_speech)
{
    barge_note_playback(&s->barge, MS(t_ms), s->gate != 0, -1);
    bool fired = barge_feed(&s->barge, MS(t_ms), FRAME_MS, vad, mic, ref);
    if (!fired && server_speech) {
        fired = barge_server_speech(&s->barge, MS(t_ms));
    }
    if (fired) {
        set_hush(s, true);
        flush(s);
        set_hush(s, false);
    }
    return fired ? 1 : 0;
}

static int nonzero(const int16_t *pcm, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (pcm[i] != 0) {
            return 1;
        }
    }
    return 0;
}

/* The person talks over the reply from T_ON on and keeps talking. */
static void test_prompt_stop(void)
{
    sim_t s;
    sim_init(&s);
    int mute_at = -1;
    int fire_at = -1;
    int last_sound = -1;
    int sound_after_fire = 0;
    int ref_after_fire = 0;
    int played_before = 0;
    int silent_before_fire = 0;
    for (int t = 0; t < SIM_END_MS; t += FRAME_MS) {
        (void)audio_frame(&s);
        if (nonzero(s.dac, CHUNK)) {
            last_sound = t;
            if (fire_at >= 0) {
                sound_after_fire = 1;
            }
        } else if (t > 500 && fire_at < 0) {
            silent_before_fire = 1;
        }
        if (fire_at >= 0 && nonzero(s.refout, CHUNK)) {
            ref_after_fire = 1;
        }
        if (t < T_ON && nonzero(s.dac, CHUNK)) {
            played_before = 1;
        }
        bool vad = t >= T_ON + VAD_LAG_MS;
        int mic = t >= T_ON ? 5000 : 300;
        if (wake_frame(&s, t, vad, mic, 3000, false) && fire_at < 0) {
            fire_at = t;
        }
        if (mute_at < 0 && s.dac_muted) {
            mute_at = t;
        }
    }
    int fire_ms = fire_at - T_ON;
    int silent_ms = last_sound + FRAME_MS - T_ON;
    printf("   speech onset -> stop (DAC muted, reply flushed): %d ms; last reply audio on the speaker ends %d ms"
           " after onset\n",
           fire_ms, silent_ms);
    expect("the reply was playing before the person spoke", played_before);
    expect("self-voice: the reply plays on untouched until the stop is confirmed", !silent_before_fire);
    expect("the stop is confirmed (flush + cancel)", fire_at >= 0);
    expect("the DAC is muted on the confirming frame", mute_at == fire_at);
    expect("stop within VAD onset + BARGE_HOLD_MS + one frame",
           fire_ms >= VAD_LAG_MS + BARGE_HOLD_MS - 2 * FRAME_MS && fire_ms <= VAD_LAG_MS + BARGE_HOLD_MS + FRAME_MS);
    expect("speaker silent from the stop on (no TX DMA tail)", !sound_after_fire);
    expect("speaker silent within ~350 ms of speech onset", silent_ms <= VAD_LAG_MS + BARGE_HOLD_MS + FRAME_MS);
    expect("AEC reference silent from the stop on", !ref_after_fire);
    expect("the reply is discarded, nothing left to resume", s.ring.count == 0 && s.gate == 0);
    expect("DAC unmuted again once the DMA held only silence", !s.dac_muted && !s.hs.on);
    sim_free(&s);
}

static int16_t g_heard[(size_t)PLAY_RATE_HZ * SIM_END_MS / 1000 + CHUNK];

static int plays_through(sim_t *s, size_t n_heard)
{
    size_t first = 0;
    while (first < n_heard && g_heard[first] == 0) {
        first++;
    }
    if (first == n_heard) {
        return 0;
    }
    for (size_t i = first; i < n_heard; i++) {
        if (g_heard[i] != reply_sample(i - first)) {
            return 0;
        }
    }
    return s->gate == 1;
}

static void test_own_voice_bursts_play_on(void)
{
    static const int burst_frames[] = {2, 3, 4, 5};
    for (size_t b = 0; b < sizeof(burst_frames) / sizeof(burst_frames[0]); b++) {
        sim_t s;
        sim_init(&s);
        int fired = 0;
        int muted = 0;
        size_t n = 0;
        for (int t = 0; t < SIM_END_MS; t += FRAME_MS) {
            (void)audio_frame(&s);
            memcpy(g_heard + n, s.dac, sizeof(s.dac));
            n += CHUNK;
            muted |= s.dac_muted || s.hs.on;
            int ph = t % 480;
            bool burst = t >= 1000 && ph < burst_frames[b] * FRAME_MS;
            bool server = t >= 1000 && ph == (burst_frames[b] + 3) * FRAME_MS;
            fired |= wake_frame(&s, t, burst, burst ? 5000 : 300, 3000, server);
        }
        char name[160];
        snprintf(name, sizeof(name), "self-voice: %d ms own-voice bursts with server speech never mute the speaker",
                 burst_frames[b] * FRAME_MS);
        expect(name, !muted);
        snprintf(name, sizeof(name), "self-voice: %d ms own-voice bursts with server speech never stop the reply",
                 burst_frames[b] * FRAME_MS);
        expect(name, !fired && s.gate == 1 && s.ring.count > 0);
        snprintf(name, sizeof(name), "self-voice: through %d ms own-voice bursts the reply plays sample for sample",
                 burst_frames[b] * FRAME_MS);
        expect(name, plays_through(&s, n));
        sim_free(&s);
    }
}

/* Groky's own echo (loud VAD, AEC output well under the reference) and a
 * server speech_started on it: no mute, no stop, the reply plays on. */
static void test_echo_does_not_stop(void)
{
    sim_t s;
    sim_init(&s);
    int stopped = 0;
    int muted = 0;
    int silent_frames = 0;
    for (int t = 0; t < 8000; t += FRAME_MS) {
        (void)audio_frame(&s);
        if (t > 500 && t < 8000 && !nonzero(s.dac, CHUNK)) {
            silent_frames++;
        }
        stopped |= wake_frame(&s, t, t >= 400, 900, 6000, t == 3000 || t == 5000);
        muted |= s.dac_muted;
    }
    expect("own echo never mutes the speaker", !muted);
    expect("own echo plus server VAD never stops the reply", !stopped);
    expect("the reply plays on without a gap", silent_frames == 0);
    sim_free(&s);
}

static void test_server_confirms(void)
{
    sim_t s;
    sim_init(&s);
    int fired_at = -1;
    int server_at = -1;
    int run_at_server = 0;
    for (int t = 0; t < SIM_END_MS && fired_at < 0; t += FRAME_MS) {
        (void)audio_frame(&s);
        bool loud = t >= T_ON + VAD_LAG_MS && t < T_ON + VAD_LAG_MS + 5 * FRAME_MS;
        bool server = server_at < 0 && t >= T_ON + VAD_LAG_MS + 4 * FRAME_MS;
        if (server) {
            server_at = t;
        }
        int fired = wake_frame(&s, t, t >= T_ON + VAD_LAG_MS, loud ? 5000 : 200, 3000, server);
        if (server) {
            run_at_server = s.barge.fired_run_ms;
        }
        if (fired) {
            fired_at = t;
        }
    }
    expect("server speech_started backs a live device run and stops the reply",
           fired_at >= 0 && fired_at == server_at && run_at_server >= BARGE_SERVER_RUN_MS &&
               run_at_server < BARGE_HOLD_MS);
    expect("and the reply is discarded", s.ring.count == 0 && s.gate == 0);
    sim_free(&s);
}

/* Full duplex: every mic frame of the reply goes up (audible, drain block,
 * hush); only the ring-out after it is held. Without duplex none is sent. */
static void test_uplink_during_playback(void)
{
    barge_t b;
    memset(&b, 0, sizeof(b));
    barge_reset(&b, -MS(BARGE_ARM_MS));
    int sent_duplex = 0;
    int sent_old = 0;
    int frames = 0;
    int tail_held = 0;
    for (int t = 0; t < 6000; t += FRAME_MS) {
        bool busy = t < 4000;
        bool audible = busy && t >= 160;
        int drain = t >= 3400 && busy ? 4000 - t : -1;
        barge_note_playback(&b, MS(t), busy, drain);
        bool tail = barge_echo_guard(&b, MS(t));
        if (audible) {
            frames++;
            sent_duplex += !barge_uplink_guard(true, audible, busy, tail);
            sent_old += !barge_uplink_guard(false, audible, busy, tail);
        } else if (!busy && tail) {
            tail_held += barge_uplink_guard(true, audible, busy, tail);
        }
    }
    printf("   reply frames %d: sent with duplex %d, sent before %d; post-reply tail frames held %d\n", frames,
           sent_duplex, sent_old, tail_held);
    expect("full duplex sends every mic frame of the reply", sent_duplex == frames && frames > 100);
    expect("without duplex none of them are sent", sent_old == 0);
    expect("only the post-reply ring-out is held", tail_held > 0 && tail_held * FRAME_MS <= BARGE_TAIL_MS + FRAME_MS);
}

/* hush-gate: live, speaker echo after the AEC spiked to rms 684 during the
 * reply and hushed it for 610 ms. Spikes of echo and short bursts of
 * qualifying audio leave the reply playing without a gap. */
static void test_echo_spike_plays_on(void)
{
    sim_t s;
    sim_init(&s);
    int muted = 0;
    int stopped = 0;
    int gap = 0;
    for (int t = 0; t < SIM_END_MS; t += FRAME_MS) {
        (void)audio_frame(&s);
        if (t > 500 && !nonzero(s.dac, CHUNK)) {
            gap = 1;
        }
        /* Every 320 ms: two frames of a 684 rms echo spike with the VAD on,
         * the speaker reference at 1500 (68%: over a 30% ratio). */
        int ph = t % 320;
        bool spike = t >= 1000 && ph < 2 * FRAME_MS;
        stopped |= wake_frame(&s, t, spike, spike ? 684 : 300, 1500, false);
        muted |= s.dac_muted;
    }
    expect("hush-gate: 684 rms echo spikes never mute the reply", !muted && !stopped);
    expect("hush-gate: the reply plays through the echo spikes without a gap", !gap);
    sim_free(&s);

    sim_init(&s);
    muted = 0;
    stopped = 0;
    gap = 0;
    for (int t = 0; t < SIM_END_MS; t += FRAME_MS) {
        (void)audio_frame(&s);
        if (t > 500 && !nonzero(s.dac, CHUNK)) {
            gap = 1;
        }
        /* Every 320 ms: a 64 ms (two-frame) burst at a qualifying level. */
        int ph = t % 320;
        bool burst = t >= 1000 && ph < 2 * FRAME_MS;
        stopped |= wake_frame(&s, t, burst, burst ? 5000 : 300, 3000, false);
        muted |= s.dac_muted;
    }
    expect("hush-gate: 64 ms qualifying bursts never mute the reply", !muted && !stopped);
    expect("hush-gate: the reply plays through the bursts without a gap", !gap);
    sim_free(&s);
}

int main(void)
{
    test_prompt_stop();
    test_own_voice_bursts_play_on();
    test_echo_does_not_stop();
    test_server_confirms();
    test_uplink_during_playback();
    test_echo_spike_plays_on();
    if (g_failed) {
        fprintf(stderr, "%d barge-stop checks failed\n", g_failed);
        return 1;
    }
    printf("barge-stop checks passed\n");
    return 0;
}
