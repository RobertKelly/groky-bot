/* Echo guard: peak-held barge-in reference, drain and tail gating,
 * pre-roll trimming on a fire, and the AEC reference delay line.
 *
 * The speaker RMS falls to about 0 between words and at sentence tails while
 * the echo does not, so an instantaneous ratio lets Groky's own voice barge
 * in. */
#include "aec_ref.h"
#include "barge.h"
#include "convo.h"

#include <stdio.h>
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
#define FRAME 32

static void fresh(barge_t *b, int64_t at_ms)
{
    memset(b, 0, sizeof(*b));
    barge_reset(b, MS(at_ms) - MS(BARGE_ARM_MS));
}

/* One frame of the wake task: playback state first, then the detector. */
static int frame(barge_t *b, int64_t t_ms, bool busy, int drain_ms, int vad, int mic, int ref)
{
    barge_note_playback(b, MS(t_ms), busy, drain_ms);
    return barge_feed(b, MS(t_ms), FRAME, vad != 0, mic, ref);
}

static void test_peak_hold(void)
{
    barge_t b;
    fresh(&b, 0);
    expect("hold takes the speaker peak", barge_ref_track(&b, MS(1000), FRAME, 8000) == 8000);
    expect("hold keeps the peak between words", barge_ref_track(&b, MS(1100), FRAME, 0) == 8000);
    expect("hold keeps the peak at the hold edge",
           barge_ref_track(&b, MS(1000 + BARGE_REF_HOLD_MS), FRAME, 0) == 8000);
    int after = barge_ref_track(&b, MS(1000 + BARGE_REF_HOLD_MS + FRAME), FRAME, 0);
    expect("hold decays after the hold time", after < 8000 && after > 0);
    int t = 1000 + BARGE_REF_HOLD_MS + FRAME;
    int level = after;
    for (int i = 0; i < 100; i++) {
        t += FRAME;
        level = barge_ref_track(&b, MS(t), FRAME, 0);
    }
    expect("hold decays to the live level", level < 100);
    expect("a new peak resets the hold", barge_ref_track(&b, MS(t + FRAME), FRAME, 3000) == 3000);
    expect("hold never sits under the live level", barge_ref_track(&b, MS(t + 5000), FRAME, 2500) >= 2500);
}

/* Echo at 1500 rms after AEC while the speaker swings between 6000
 * on words and ~0 in the gaps. The instantaneous ratio let the gaps fire. */
static void test_echo_between_words(void)
{
    barge_t b;
    fresh(&b, 0);
    int fired = 0;
    /* 600 ms words, 450 ms pauses: an instantaneous reference reads 0 for
     * longer than BARGE_HOLD_MS in every pause. */
    for (int t = 1000; t < 9400; t += FRAME) {
        bool word = ((t - 1000) % 1050) < 600;
        fired |= frame(&b, t, true, -1, 1, 160, word ? 6000 : 0);
    }
    expect("echo between words does not fire", !fired);
}

static void test_real_speech_still_fires(void)
{
    barge_t b;
    fresh(&b, 0);
    int at = -1;
    for (int t = 1000; t < 4000 && at < 0; t += FRAME) {
        if (frame(&b, t, true, -1, 1, 5000, 3000)) {
            at = t;
        }
    }
    expect("loud speech over Groky still fires", at >= 0);
    expect("fire still waits for the hold time", at >= 1000 + BARGE_HOLD_MS - FRAME && at <= 1000 + BARGE_HOLD_MS + 2 * FRAME);
    int keep = barge_keep_ms(&b, CONVO_BARGE_PREROLL_MS);
    expect("fire keeps the qualifying run plus a lead", keep >= BARGE_HOLD_MS && keep <= BARGE_HOLD_MS + BARGE_LEAD_MS + FRAME);
    expect("fire keeps less than the 600 ms pre-roll", keep < CONVO_BARGE_PREROLL_MS);
    expect("keep is capped", barge_keep_ms(&b, 100) == 100);
}

static void test_drain_block(void)
{
    barge_t b;
    fresh(&b, 0);
    /* The reply has arrived; the ring drains its last words. */
    int fired = 0;
    for (int t = 1000; t < 1600; t += FRAME) {
        fired |= frame(&b, t, true, BARGE_DRAIN_BLOCK_MS - (t - 1000), 1, 5000, 100);
    }
    expect("no fire while the last words drain", !fired);
    expect("echo guard is up while draining", barge_echo_guard(&b, MS(1600)));

    /* Still arriving (drain -1) or a long way to go: not blocked. */
    fresh(&b, 0);
    for (int t = 1000; t < 1200; t += FRAME) {
        frame(&b, t, true, 5000, 0, 0, 3000);
    }
    expect("no guard with seconds of reply left", !barge_echo_guard(&b, MS(1200)));
}

static void test_tail(void)
{
    barge_t b;
    fresh(&b, 0);
    frame(&b, 1000, true, -1, 0, 0, 3000);
    frame(&b, 1032, false, -1, 0, 0, 0);
    expect("tail guard after the speaker stops", barge_echo_guard(&b, MS(1032 + BARGE_TAIL_MS - 1)));
    expect("tail guard ends", !barge_echo_guard(&b, MS(1032 + BARGE_TAIL_MS)));

    /* Quiet idle: nothing was playing, so no guard (wake capture stays open). */
    fresh(&b, 0);
    for (int t = 0; t < 2000; t += FRAME) {
        barge_note_playback(&b, MS(t), false, -1);
    }
    expect("no guard when nothing played", !barge_echo_guard(&b, MS(2000)));
}

static void test_tail_skipped_after_barge(void)
{
    barge_t b;
    fresh(&b, 0);
    int at = -1;
    for (int t = 1000; t < 3000 && at < 0; t += FRAME) {
        if (frame(&b, t, true, -1, 1, 5000, 1000)) {
            at = t;
        }
    }
    expect("barge fired for the tail test", at >= 0);
    /* The reply is flushed; the person is mid-sentence. */
    frame(&b, at + FRAME, false, -1, 1, 5000, 0);
    expect("no tail guard over the person's own barge-in", !barge_echo_guard(&b, MS(at + 2 * FRAME)));

    /* "hey grok" over Groky: same rule. */
    fresh(&b, 0);
    frame(&b, 1000, true, 300, 0, 0, 3000);
    barge_skip_tail(&b);
    frame(&b, 1032, true, 268, 0, 0, 3000);
    frame(&b, 1064, false, -1, 1, 4000, 0);
    expect("no guard after a wake over Groky", !barge_echo_guard(&b, MS(1100)));
    /* The next reply gets the guard again. */
    barge_reset(&b, MS(2000));
    frame(&b, 2400, true, -1, 0, 0, 3000);
    frame(&b, 2432, false, -1, 0, 0, 0);
    expect("next reply gets its tail guard", barge_echo_guard(&b, MS(2500)));
}

static void test_echo_listen_window(void)
{
    barge_t b;
    fresh(&b, 0);
    frame(&b, 1000, true, -1, 0, 0, 7000);
    frame(&b, 1032, false, -1, 0, 0, 0);
    expect("echo listen stays up past the uplink tail", barge_echo_listen(&b, MS(1032 + BARGE_TAIL_MS)));
    expect("echo listen covers late server VAD", barge_echo_listen(&b, MS(1032 + 1370)));
    expect("echo listen ends after the server VAD window", !barge_echo_listen(&b, MS(1032 + BARGE_ECHO_LISTEN_MS)));
    expect("uplink tail still ends at BARGE_TAIL_MS", !barge_echo_guard(&b, MS(1032 + BARGE_TAIL_MS)));

    fresh(&b, 0);
    barge_ref_track(&b, MS(900), FRAME, 7013);
    frame(&b, 1000, true, -1, 1, 800, 7013);
    frame(&b, 1032, false, -1, 1, 800, 0);
    expect("residual echo after playback is not the person",
           !barge_user_speech(&b, MS(1064), FRAME, true, false, false, false, 800, 0));
    expect("loud speech after playback is the person",
           barge_user_speech(&b, MS(1096), FRAME, true, false, false, false, 5000, 0));

    fresh(&b, 0);
    int at = -1;
    for (int t = 1000; t < 3000 && at < 0; t += FRAME) {
        if (frame(&b, t, true, -1, 1, 5000, 1000)) {
            at = t;
        }
    }
    expect("barge fired for the echo listen test", at >= 0);
    frame(&b, at + FRAME, false, -1, 1, 5000, 0);
    expect("barge-in still opens the echo listen window", barge_echo_listen(&b, MS(at + 2 * FRAME)));
    expect("barge-in still skips the uplink tail", !barge_echo_guard(&b, MS(at + 2 * FRAME)));
}

static void test_aec_ref(void)
{
    expect("delay from the default TX queue",
           aec_ref_delay_ms(AEC_TX_DMA_DESC, AEC_TX_DMA_FRAMES, 16000, AEC_REF_MARGIN_MS) == 120 - AEC_REF_MARGIN_MS);
    expect("delay never negative", aec_ref_delay_ms(1, 16, 16000, 50) == 0);
    expect("delay capped", aec_ref_delay_ms(64, 1024, 16000, 0) == AEC_REF_MAX_MS);
    expect("bad geometry is no delay", aec_ref_delay_ms(0, 240, 16000, 0) == 0);
    /* The Kconfig default sits on the computed value and keeps the echo
     * after its reference (causal) with the margin to spare. */
    int d = aec_ref_delay_ms(AEC_TX_DMA_DESC, AEC_TX_DMA_FRAMES, 16000, AEC_REF_MARGIN_MS);
    expect("delay leaves the echo after its reference", d < 120);
    expect("delay is 96 ms", d == 96);
    expect("TX DMA queue is 120 ms", AEC_TX_DMA_DESC * AEC_TX_DMA_FRAMES * 1000 / 16000 == 120);
    expect("delay fits the reference line", d <= AEC_REF_MAX_MS);

    int16_t line[64];
    aec_ref_t r;
    expect("line init", aec_ref_init(&r, line, 64, 40));
    int16_t pcm[100];
    for (int i = 0; i < 100; i++) {
        pcm[i] = (int16_t)(i + 1);
    }
    aec_ref_run(&r, pcm, 30);
    aec_ref_run(&r, pcm + 30, 70);
    int ok = 1;
    for (int i = 0; i < 100; i++) {
        int want = i < 40 ? 0 : i - 40 + 1;
        ok &= pcm[i] == want;
    }
    expect("samples come out 40 later across chunk edges", ok);

    expect("too small a buffer passes through", !aec_ref_init(&r, line, 8, 40));
    int16_t one[3] = {7, 8, 9};
    aec_ref_run(&r, one, 3);
    expect("pass-through leaves audio alone", one[0] == 7 && one[2] == 9);
    expect("zero delay passes through", !aec_ref_init(&r, line, 64, 0));
}

/* barge-stop: the DAC is muted at the hush. What the delay line still
 * holds will never play, so the reference must go silent at once, or the
 * AEC subtracts echo that is not there (and adds it to the person's words). */
static void test_aec_ref_clear(void)
{
    aec_ref_t r;
    int16_t line[64];
    int16_t pcm[40];
    expect("clear line init", aec_ref_init(&r, line, 64, 40));
    for (int i = 0; i < 40; i++) {
        pcm[i] = (int16_t)(1000 + i);
    }
    aec_ref_run(&r, pcm, 40);
    aec_ref_clear(&r);
    for (int i = 0; i < 40; i++) {
        pcm[i] = 0;
    }
    aec_ref_run(&r, pcm, 40);
    int silent = 1;
    for (int i = 0; i < 40; i++) {
        silent &= pcm[i] == 0;
    }
    expect("cleared line plays no stale reference", silent);
    for (int i = 0; i < 40; i++) {
        pcm[i] = 7;
    }
    aec_ref_run(&r, pcm, 40);
    aec_ref_run(&r, pcm, 40);
    expect("line still delays after a clear", pcm[0] == 7 && pcm[39] == 7);
    aec_ref_clear(NULL);
    aec_ref_t off;
    memset(&off, 0, sizeof(off));
    aec_ref_clear(&off);
    expect("clearing an unused line is a no-op", off.buf == NULL);
}

static void test_hw_ref_slot(void)
{
    expect("slot 1 of a 4-slot TDM frame is the hardware reference", aec_ref_hw_slot(1, 4) == 1);
    expect("slot 3 is the last valid slot", aec_ref_hw_slot(3, 4) == 3);
    expect("-1 keeps the software delayed reference", aec_ref_hw_slot(-1, 4) == -1);
    expect("a slot past the frame falls back to software", aec_ref_hw_slot(4, 4) == -1);
    expect("a 2-slot frame has no slot 2", aec_ref_hw_slot(2, 2) == -1);
    expect("no slots, no hardware reference", aec_ref_hw_slot(0, 0) == -1);

    int16_t tdm[4 * 160];
    for (int i = 0; i < 160; i++) {
        tdm[i * 4 + 0] = 9000;
        tdm[i * 4 + 1] = (int16_t)((i & 1) ? 2696 : -2696);
        tdm[i * 4 + 2] = -9000;
        tdm[i * 4 + 3] = 0;
    }
    expect("slot RMS reads only the loopback slot", barge_slot_rms(tdm, 160, 4, 1) == 2696);
    expect("slot RMS of the mic slot", barge_slot_rms(tdm, 160, 4, 0) == 9000);
    expect("slot RMS of a silent slot is 0", barge_slot_rms(tdm, 160, 4, 3) == 0);
    expect("slot RMS rejects a slot outside the frame", barge_slot_rms(tdm, 160, 4, 4) == 0);
    expect("slot RMS of nothing is 0", barge_slot_rms(NULL, 160, 4, 1) == 0 && barge_slot_rms(tdm, 0, 4, 1) == 0);
    int16_t full[2] = {-32768, -32768};
    expect("slot RMS handles full scale", barge_slot_rms(full, 1, 2, 0) == 32768);

    aec_ref_t unused;
    memset(&unused, 0, sizeof(unused));
    int16_t mono[4] = {100, 200, 300, 400};
    aec_ref_run(&unused, mono, 4);
    aec_ref_clear(&unused);
    expect("an unallocated delay line passes audio through", mono[0] == 100 && mono[3] == 400);
}

int main(void)
{
    test_hw_ref_slot();
    test_peak_hold();
    test_echo_between_words();
    test_real_speech_still_fires();
    test_drain_block();
    test_tail();
    test_tail_skipped_after_barge();
    test_echo_listen_window();
    test_aec_ref();
    test_aec_ref_clear();
    if (g_failed) {
        fprintf(stderr, "%d echo guard checks failed\n", g_failed);
        return 1;
    }
    printf("echo guard checks passed\n");
    return 0;
}
