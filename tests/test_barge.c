#include "barge.h"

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
/* The wake task caps the barge-in pre-roll at CONVO_BARGE_PREROLL_MS. */
#define CONVO_TEST_CAP 600

/* Feed frames from t0 for dur ms. Returns the ms offset of the first fire,
 * or -1. */
static int run(barge_t *b, int64_t t0_ms, int dur_ms, int vad, int mic, int ref)
{
    for (int t = 0; t < dur_ms; t += FRAME) {
        if (barge_feed(b, MS(t0_ms + t), FRAME, vad != 0, mic, ref)) {
            return t;
        }
    }
    return -1;
}

int main(void)
{
    barge_t b;
    memset(&b, 0, sizeof(b));

    /* Talking over Groky fires after the hold time. */
    barge_reset(&b, -MS(BARGE_ARM_MS));
    int at = run(&b, 1000, 2000, 1, 3000, 2000);
    expect("speech over Groky fires", at >= 0);
    expect("fire waits for the hold time", at >= BARGE_HOLD_MS - FRAME && at <= BARGE_HOLD_MS + FRAME);

    /* Residual echo: VAD on, AEC output small next to the reference. */
    memset(&b, 0, sizeof(b));
    barge_reset(&b, -MS(BARGE_ARM_MS));
    expect("Groky's own echo does not fire", run(&b, 1000, 4000, 1, 900, 8000) < 0);

    /* Quiet room under the absolute floor, even with no playback level. */
    memset(&b, 0, sizeof(b));
    barge_reset(&b, -MS(BARGE_ARM_MS));
    expect("quiet VAD blip does not fire", run(&b, 1000, 4000, 1, BARGE_FLOOR_RMS - 1, 0) < 0);

    /* Loud noise the VAD calls non-speech. */
    memset(&b, 0, sizeof(b));
    barge_reset(&b, -MS(BARGE_ARM_MS));
    expect("non-speech noise does not fire", run(&b, 1000, 4000, 0, 6000, 1000) < 0);

    /* AEC still converging right after playback starts. */
    memset(&b, 0, sizeof(b));
    barge_reset(&b, MS(5000));
    expect("no fire while AEC converges", run(&b, 5000, BARGE_ARM_MS - FRAME, 1, 5000, 100) < 0);
    barge_reset(&b, MS(5000));
    expect("no fire 580 ms into playback", run(&b, 5000, 580, 1, 7596, 3638) < 0);
    expect("fires once armed", run(&b, 5000 + BARGE_ARM_MS, 1000, 1, 5000, 100) >= 0);

    /* Short words (a cough, "uh") under the hold time do not fire. */
    memset(&b, 0, sizeof(b));
    barge_reset(&b, -MS(BARGE_ARM_MS));
    int fired = 0;
    for (int k = 0; k < 10; k++) {
        int64_t t0 = 1000 + k * 500;
        fired |= run(&b, t0, BARGE_HOLD_MS - 2 * FRAME, 1, 4000, 1000) >= 0;
        fired |= run(&b, t0 + BARGE_HOLD_MS - 2 * FRAME, 200, 0, 0, 1000) >= 0;
    }
    expect("short bursts separated by silence do not fire", !fired);

    /* A one-frame VAD dropout inside real speech is tolerated. */
    memset(&b, 0, sizeof(b));
    barge_reset(&b, -MS(BARGE_ARM_MS));
    int hit = run(&b, 1000, 160, 1, 4000, 1000) >= 0;
    hit |= run(&b, 1160, FRAME, 0, 0, 1000) >= 0;
    hit |= run(&b, 1160 + FRAME, 200, 1, 4000, 1000) >= 0;
    expect("one-frame dropout still fires", hit);

    /* Cooldown: a second fire right after the first is held off. */
    memset(&b, 0, sizeof(b));
    barge_reset(&b, -MS(BARGE_ARM_MS));
    at = run(&b, 1000, 1000, 1, 4000, 1000);
    int again = run(&b, 1000 + at + FRAME, BARGE_COOLDOWN_MS - 400, 1, 4000, 1000);
    expect("cooldown holds a second fire", at >= 0 && again < 0);

    /* RMS helper. */
    {
        int16_t pcm[64];
        for (int i = 0; i < 64; i++) {
            pcm[i] = (i & 1) ? 1000 : -1000;
        }
        expect("rms of a square wave", barge_rms(pcm, 64) == 1000);
        for (int i = 0; i < 64; i++) {
            pcm[i] = -32768;
        }
        expect("rms at full scale", barge_rms(pcm, 64) == 32768);
        expect("rms of nothing", barge_rms(NULL, 0) == 0);
    }

    /* wake-duplex-barge: the kept pre-roll is the whole run, gaps included,
     * plus a lead that covers the VAD onset lag. Counting only qualifying
     * frames cut the first word whenever the run had a dropout. */
    {
        barge_t k;
        memset(&k, 0, sizeof(k));
        barge_reset(&k, -MS(BARGE_ARM_MS));
        int fired = -1;
        int64_t t0 = 2000;
        /* 64 ms speech, 64 ms dropout (tolerated), then speech to the fire. */
        for (int t = 0; t < 2000 && fired < 0; t += FRAME) {
            int vad = !(t >= 64 && t < 128);
            if (barge_feed(&k, MS(t0 + t), FRAME, vad != 0, 3000, 2000)) {
                fired = t;
            }
        }
        expect("run with a dropout still fires", fired > 0);
        expect("fired run counts only speech frames",
               k.fired_run_ms >= BARGE_HOLD_MS && k.fired_run_ms < BARGE_HOLD_MS + FRAME);
        expect("fired span covers the dropout too", k.fired_span_ms == k.fired_run_ms + 64);
        expect("keep is the span plus the VAD lead",
               barge_keep_ms(&k, CONVO_TEST_CAP) == k.fired_span_ms + BARGE_LEAD_MS);
        expect("lead covers the 128 ms VAD onset lag", BARGE_LEAD_MS >= 128 + FRAME);
        expect("keep stays under the cap", barge_keep_ms(&k, 200) == 200);
    }

    {
        barge_t d;
        memset(&d, 0, sizeof(d));
        barge_reset(&d, -MS(BARGE_ARM_MS));
        int t = 1000;
        int early = barge_feed(&d, MS(t), FRAME, true, 3000, 2000);
        expect("a qualifying frame is the person", barge_heard_person(&d, MS(t)));
        for (int k = 1; k < BARGE_HOLD_MS / FRAME - 1; k++) {
            t += FRAME;
            early |= barge_feed(&d, MS(t), FRAME, true, 3000, 2000);
        }
        expect("self-voice: a run one frame short of BARGE_HOLD_MS does not fire", !early);
        expect("self-voice: the server confirm run is reached well before the fire",
               BARGE_SERVER_RUN_MS < BARGE_HOLD_MS);
        int fired_at = -1;
        for (int s = 0; s < 1000 && fired_at < 0; s += FRAME) {
            t += FRAME;
            if (barge_feed(&d, MS(t), FRAME, true, 3000, 2000)) {
                fired_at = t;
            }
        }
        expect("talking on confirms the stop", fired_at > 0);
        expect("confirm at BARGE_HOLD_MS of run", fired_at - 1000 + FRAME >= BARGE_HOLD_MS &&
                                                       fired_at - 1000 + FRAME <= BARGE_HOLD_MS + FRAME);
        expect("confirm plus the 128 ms VAD onset is inside ~350 ms", 128 + BARGE_HOLD_MS + FRAME <= 352);

        barge_t e;
        memset(&e, 0, sizeof(e));
        barge_reset(&e, -MS(BARGE_ARM_MS));
        int fired = 0;
        int person = 0;
        for (int s = 1000; s < 5000; s += FRAME) {
            fired |= barge_feed(&e, MS(s), FRAME, true, 900, 8000);
            person |= barge_heard_person(&e, MS(s));
        }
        expect("residual echo never fires", !fired);
        expect("residual echo is never the person", !person);
        memset(&e, 0, sizeof(e));
        barge_reset(&e, -MS(BARGE_ARM_MS));
        for (int s = 1000; s < 3000; s += FRAME) {
            fired |= barge_feed(&e, MS(s), FRAME, true, BARGE_FLOOR_RMS - 1, 0);
            fired |= barge_feed(&e, MS(s), FRAME, false, 6000, 1000);
        }
        expect("quiet blips and non-speech noise never fire", !fired);
        expect("and give the server nothing to confirm", !barge_server_speech(&e, MS(3000)));

        barge_reset(&d, MS(t));
        fired = 0;
        for (int s = 0; s < BARGE_ARM_MS - FRAME; s += FRAME) {
            t += FRAME;
            fired |= barge_feed(&d, MS(t), FRAME, true, 3000, 2000);
        }
        expect("no fire before the AEC has armed", !fired);
        barge_t g;
        memset(&g, 0, sizeof(g));
        barge_reset(&g, -MS(BARGE_ARM_MS));
        barge_note_playback(&g, MS(5000), true, 300);
        fired = 0;
        for (int s = 0; s < 300; s += FRAME) {
            fired |= barge_feed(&g, MS(5000 + s), FRAME, true, 3000, 2000);
        }
        expect("no fire inside the drain guard", !fired);
        expect("no server confirm inside the drain guard", !barge_server_speech(&g, MS(5300)));
    }

    {
        barge_t h;
        memset(&h, 0, sizeof(h));
        barge_reset(&h, -MS(BARGE_ARM_MS));
        int t = 1000;
        int fired = 0;
        for (int s = 0; s < 5; s++, t += FRAME) {
            fired |= barge_feed(&h, MS(t), FRAME, true, 3000, 2000);
        }
        for (int s = 0; s < 40; s++, t += FRAME) {
            fired |= barge_feed(&h, MS(t), FRAME, false, 100, 2000);
        }
        expect("self-voice: a 160 ms burst never stops the reply", !fired);
        for (int s = 0; s < 5; s++, t += FRAME) {
            fired |= barge_feed(&h, MS(t), FRAME, true, 3000, 2000);
        }
        expect("self-voice: a later burst starts a fresh run, no stop", !fired);

        memset(&h, 0, sizeof(h));
        barge_reset(&h, -MS(BARGE_ARM_MS));
        t = 1000;
        fired = 0;
        for (int s = 0; s < 5; s++, t += FRAME) {
            fired |= barge_feed(&h, MS(t), FRAME, true, 3000, 2000);
        }
        for (int s = 0; s < BARGE_GAP_MS / FRAME; s++, t += FRAME) {
            fired |= barge_feed(&h, MS(t), FRAME, false, 100, 2000);
        }
        expect("a short break does not fire", !fired);
        fired = barge_feed(&h, MS(t), FRAME, true, 3000, 2000);
        expect("speech that comes back within the gap confirms the stop", fired);
    }

    /* barge-stop: the server's VAD confirms a stop only when the device
     * heard the person too; alone it is Groky's own voice. */
    {
        barge_t s;
        memset(&s, 0, sizeof(s));
        barge_reset(&s, -MS(BARGE_ARM_MS));
        expect("server speech before the arm does not stop", !barge_server_speech(&s, MS(100)));
        for (int t = 1000; t < 3000; t += FRAME) {
            barge_feed(&s, MS(t), FRAME, true, 900, 8000);
        }
        expect("server speech over pure echo does not stop", !barge_server_speech(&s, MS(3000)));
        int fired = 0;
        for (int k = 0; k < BARGE_SERVER_RUN_MS / FRAME; k++) {
            fired |= barge_feed(&s, MS(3000 + k * FRAME), FRAME, true, 9000, 2000);
        }
        expect("a BARGE_SERVER_RUN_MS run alone does not stop", !fired);
        expect("server speech after a BARGE_SERVER_RUN_MS run stops", barge_server_speech(&s, MS(3150)));
        expect("cooldown after a stop", !barge_server_speech(&s, MS(3250)));

        memset(&s, 0, sizeof(s));
        barge_reset(&s, -MS(BARGE_ARM_MS));
        for (int k = 0; k < BARGE_SERVER_RUN_MS / FRAME - 1; k++) {
            barge_feed(&s, MS(1000 + k * FRAME), FRAME, true, 3000, 2000);
        }
        expect("self-voice: server speech after a run under BARGE_SERVER_RUN_MS does not stop",
               !barge_server_speech(&s, MS(1200)));

        memset(&s, 0, sizeof(s));
        barge_reset(&s, -MS(BARGE_ARM_MS));
        barge_feed(&s, MS(1000), FRAME, true, 3000, 2000);
        expect("self-voice: one qualifying frame plus server speech does not stop",
               !barge_server_speech(&s, MS(1100)));

        memset(&s, 0, sizeof(s));
        barge_reset(&s, -MS(BARGE_ARM_MS));
        int t = 1000;
        for (int k = 0; k < BARGE_SERVER_RUN_MS / FRAME; k++, t += FRAME) {
            barge_feed(&s, MS(t), FRAME, true, 3000, 2000);
        }
        barge_feed(&s, MS(t), FRAME, false, 100, 2000);
        expect("server speech within a gap of the run stops", barge_server_speech(&s, MS(t)));
        memset(&s, 0, sizeof(s));
        barge_reset(&s, -MS(BARGE_ARM_MS));
        t = 1000;
        for (int k = 0; k < BARGE_SERVER_RUN_MS / FRAME + 1; k++, t += FRAME) {
            barge_feed(&s, MS(t), FRAME, true, 3000, 2000);
        }
        for (int k = 0; k <= BARGE_GAP_MS / FRAME; k++, t += FRAME) {
            barge_feed(&s, MS(t), FRAME, false, 100, 2000);
        }
        expect("self-voice: server speech after the run broke does not stop", !barge_server_speech(&s, MS(t)));
        barge_reset(&s, MS(5000));
        expect("a new reply forgets the last run", !barge_server_speech(&s, MS(5000 + BARGE_ARM_MS)));
        expect("null detector", !barge_server_speech(NULL, MS(1)) && !barge_heard_person(NULL, MS(1)));
    }

    {
        barge_echo_resp_t er;
        memset(&er, 0, sizeof(er));
        expect("echo resp: nothing kept while the reply is done", !barge_echo_resp_keep(&er, "resp_2", false));
        expect("echo resp: no id, nothing kept", !barge_echo_resp_keep(&er, NULL, true) &&
                                                     !barge_echo_resp_keep(&er, "", true));
        char longid[BARGE_RESP_ID_MAX + 1];
        memset(longid, 'x', sizeof(longid) - 1);
        longid[sizeof(longid) - 1] = '\0';
        expect("echo resp: an id too long is not kept", !barge_echo_resp_keep(&er, longid, true));
        expect("echo resp: nothing kept takes no event",
               !barge_echo_resp_event(&er, "response.output_audio.delta", "resp_1"));
        expect("echo resp: kept while the reply still arrives", barge_echo_resp_keep(&er, "resp_2", true));
        expect("echo resp: the reply's own events pass",
               !barge_echo_resp_event(&er, "response.output_audio.delta", "resp_1") &&
                   !barge_echo_resp_event(&er, "response.done", "resp_1") &&
                   !barge_echo_resp_event(&er, "input_audio_buffer.speech_started", NULL));
        expect("echo resp: the echo response's events are taken",
               barge_echo_resp_event(&er, "response.output_item.added", "resp_2") &&
                   barge_echo_resp_event(&er, "response.output_audio.done", "resp_2") &&
                   barge_echo_resp_event(&er, "response.function_call_arguments.done", "resp_2"));
        expect("echo resp: its response.done is taken and ends it",
               barge_echo_resp_event(&er, "response.done", "resp_2") &&
                   !barge_echo_resp_event(&er, "response.output_audio.delta", "resp_2"));
        expect("echo resp: null state", !barge_echo_resp_keep(NULL, "a", true) &&
                                           !barge_echo_resp_event(NULL, "response.done", "a"));
    }

    /* barge-stop: the audio task's hush policy. Silent from the first frame,
     * the ring is not read while silent, and the DAC is unmuted only after
     * a TX DMA's worth of silence, so nothing queued before the hush plays. */
    {
        barge_hush_t hs;
        memset(&hs, 0, sizeof(hs));
        const size_t dma = 1440;
        expect("no hush plays", barge_hush_frame(&hs, false, 512, dma) == BARGE_HUSH_PLAY);
        int f = barge_hush_frame(&hs, true, 512, dma);
        expect("first hushed frame is silent and starts the hush",
               (f & BARGE_HUSH_SILENT) && (f & BARGE_HUSH_START));
        expect("next hushed frame is silent only", barge_hush_frame(&hs, true, 512, dma) == BARGE_HUSH_SILENT);
        /* Lifted after 1024 silent samples: one more frame of silence. */
        expect("lift waits for the TX DMA to hold only silence",
               barge_hush_frame(&hs, false, 512, dma) == BARGE_HUSH_SILENT);
        expect("then ends the hush (unmute)", barge_hush_frame(&hs, false, 512, dma) == BARGE_HUSH_END);
        expect("and plays", barge_hush_frame(&hs, false, 512, dma) == BARGE_HUSH_PLAY);
        expect("null hush state is silent when wanted",
               barge_hush_frame(NULL, true, 512, dma) == BARGE_HUSH_SILENT &&
                   barge_hush_frame(NULL, false, 512, dma) == BARGE_HUSH_PLAY);
    }

    /* barge-stop: mic uplink while Groky plays. Full duplex sends the
     * whole reply (audible, drain block, hush); only the post-reply tail
     * is held back. Without duplex the reply gates the uplink. */
    {
        expect("duplex: sent while the reply plays", !barge_uplink_guard(true, true, true, false));
        expect("duplex: sent through the drain block", !barge_uplink_guard(true, true, true, true));
        expect("duplex: sent while hushed (busy, paused)", !barge_uplink_guard(true, true, true, false));
        expect("duplex: post-reply ring-out held back", barge_uplink_guard(true, false, false, true));
        expect("duplex: sent once the tail ends", !barge_uplink_guard(true, false, false, false));
        expect("no duplex: dropped while audible", barge_uplink_guard(false, true, true, false));
        expect("no duplex: dropped in the echo guard", barge_uplink_guard(false, false, true, true));
        expect("no duplex: sent from response.created to first audio", !barge_uplink_guard(false, false, true, false));
    }

    /* Gain ramp (the resume after a hush): no clicks, lands on the target,
     * full gain untouched. */
    {
        int16_t pcm[256];
        for (int i = 0; i < 256; i++) {
            pcm[i] = 16000;
        }
        int gain = BARGE_GAIN_FULL_Q15;
        barge_gain_ramp(pcm, 256, &gain, BARGE_GAIN_FULL_Q15);
        expect("full gain leaves samples untouched", pcm[0] == 16000 && pcm[255] == 16000);
        gain = 0;
        barge_gain_ramp(pcm, 256, &gain, BARGE_GAIN_FULL_Q15);
        int ok = 1;
        for (int i = 1; i < 256; i++) {
            int step = pcm[i] - pcm[i - 1];
            if (step < 0 || step > 128) {
                ok = 0;
            }
        }
        expect("resume ramp is smooth and monotonic", ok && pcm[0] < 128 && pcm[255] == 16000);
        expect("resume ramp ends at full gain", gain == BARGE_GAIN_FULL_Q15);
        for (int i = 0; i < 256; i++) {
            pcm[i] = -32768;
        }
        barge_gain_ramp(pcm, 256, &gain, BARGE_GAIN_FULL_Q15);
        expect("full scale survives", pcm[0] == -32768 && pcm[255] == -32768);
        gain = 99999;
        barge_gain_ramp(NULL, 0, &gain, -5);
        expect("bad gain and target are clamped", gain == 0);
        barge_gain_ramp(pcm, 256, NULL, 0);
        expect("null gain is ignored", pcm[255] == -32768);
    }

    /* hush-gate: live, speaker echo after the AEC spiked to rms 684 during
     * playback, two frames qualified (floor 400, ratio 30%) and the reply
     * was hushed for 610 ms. Now: floor 950, ratio 45%. */
    {
        expect("self-voice: BARGE_SERVER_RUN_MS is 128", BARGE_SERVER_RUN_MS == 128);
        expect("self-voice: BARGE_SERVER_RUN_MS stays under BARGE_HOLD_MS (192)",
               BARGE_SERVER_RUN_MS < BARGE_HOLD_MS && BARGE_HOLD_MS == 192);
        expect("hush-gate: BARGE_FLOOR_RMS is 180", BARGE_FLOOR_RMS == 180);
        expect("linear AEC arm window is 2500 ms", BARGE_ARM_MS == 2500);
        expect("echo-gate: BARGE_REF_RATIO_X100 is 20", BARGE_REF_RATIO_X100 == 20);

        barge_t a;
        memset(&a, 0, sizeof(a));
        barge_reset(&a, -MS(BARGE_ARM_MS));
        int person = 0;
        int fired = 0;
        for (int k = 0; k < 10; k++) {
            int64_t t0 = 1000 + k * 300;
            for (int f = 0; f < 2; f++) {
                fired |= barge_feed(&a, MS(t0 + f * FRAME), FRAME, true, 120, 1500);
                person |= barge_heard_person(&a, MS(t0 + f * FRAME));
            }
            for (int f = 2; f < 9; f++) {
                fired |= barge_feed(&a, MS(t0 + f * FRAME), FRAME, false, 80, 1500);
            }
        }
        expect("hush-gate a: a two-frame 120 rms echo spike does not stop", !fired);
        expect("hush-gate a: the 120 rms echo spike is not the person", !person);
        memset(&a, 0, sizeof(a));
        barge_reset(&a, -MS(BARGE_ARM_MS));
        for (int t = 1000; t < 4000; t += FRAME) {
            fired |= barge_feed(&a, MS(t), FRAME, true, 120, 1500);
        }
        expect("hush-gate a: a sustained 120 rms echo does not stop", !fired && !barge_server_speech(&a, MS(4000)));
        memset(&a, 0, sizeof(a));
        barge_reset(&a, -MS(BARGE_ARM_MS));
        for (int t = 1000; t < 4000; t += FRAME) {
            fired |= barge_feed(&a, MS(t), FRAME, true, 140, 3000);
        }
        expect("hush-gate a: echo above the floor at 5% of the reference does not stop",
               !fired && !barge_server_speech(&a, MS(4000)));
        memset(&a, 0, sizeof(a));
        barge_reset(&a, -MS(BARGE_ARM_MS));
        int server = 0;
        for (int k = 0; k < 10; k++) {
            int64_t t0 = 1000 + k * 300;
            for (int f = 0; f < 2; f++) {
                fired |= barge_feed(&a, MS(t0 + f * FRAME), FRAME, true, 3000, 2000);
                person |= barge_heard_person(&a, MS(t0 + f * FRAME));
            }
            for (int f = 2; f < 9; f++) {
                fired |= barge_feed(&a, MS(t0 + f * FRAME), FRAME, false, 300, 2000);
            }
            server |= barge_server_speech(&a, MS(t0 + 9 * FRAME));
        }
        expect("hush-gate a: a 64 ms qualifying burst is heard as the person", person);
        expect("self-voice: 64 ms qualifying bursts never stop, even with server speech", !fired && !server);

        barge_t b2;
        memset(&b2, 0, sizeof(b2));
        barge_reset(&b2, -MS(BARGE_ARM_MS));
        const int mic = 600;
        const int ref = 2500;
        int agree_run = -1;
        int fire_run = -1;
        int run_ms = 0;
        for (int t = 1000; t < 2000 && fire_run < 0; t += FRAME) {
            run_ms += FRAME;
            if (barge_feed(&b2, MS(t), FRAME, true, mic, ref)) {
                fire_run = run_ms;
            } else if (agree_run < 0 && b2.run_ms >= BARGE_SERVER_RUN_MS) {
                agree_run = run_ms;
            }
        }
        printf("   self-voice b: server agreement from %d ms of run, confirm at %d ms\n", agree_run, fire_run);
        expect("self-voice b: the device backs the server from 128 ms of run", agree_run == 128);
        expect("hush-gate b: and confirms the barge-in at 192 ms", fire_run == 192);
        memset(&b2, 0, sizeof(b2));
        barge_reset(&b2, -MS(BARGE_ARM_MS));
        fired = 0;
        for (int t = 1000; t < 3000; t += FRAME) {
            fired |= barge_feed(&b2, MS(t), FRAME, true, BARGE_FLOOR_RMS - 1, 0);
        }
        expect("hush-gate b: just under the floor never stops", !fired && !barge_server_speech(&b2, MS(3000)));
        memset(&b2, 0, sizeof(b2));
        barge_reset(&b2, -MS(BARGE_ARM_MS));
        fired = 0;
        for (int t = 1000; t < 3000; t += FRAME) {
            fired |= barge_feed(&b2, MS(t), FRAME, true, 700, 4000);
        }
        expect("high-volume residual at 17% of the reference does not stop",
               !fired && !barge_server_speech(&b2, MS(3000)));
    }

    {
        static const int logged[3][2] = {{140, 5281}, {160, 8521}, {150, 4915}};
        for (int i = 0; i < 3; i++) {
            barge_t e;
            memset(&e, 0, sizeof(e));
            barge_reset(&e, -MS(BARGE_ARM_MS));
            barge_ref_track(&e, MS(900), FRAME, logged[i][1]);
            int fired = 0;
            int person = 0;
            for (int t = 1000; t < 1600; t += FRAME) {
                fired |= barge_feed(&e, MS(t), FRAME, true, logged[i][0], logged[i][1]);
                person |= barge_person_confirmed(&e, MS(t));
            }
            fired |= barge_server_speech(&e, MS(1600));
            expect("echo-gate: AEC residual echo does not fire", !fired);
            expect("echo-gate: and is not confirmed as the person", !person);
        }
        barge_t p;
        memset(&p, 0, sizeof(p));
        barge_reset(&p, -MS(BARGE_ARM_MS));
        barge_ref_track(&p, MS(900), FRAME, 4915);
        int at = -1;
        for (int t = 1000; t < 2000 && at < 0; t += FRAME) {
            if (barge_feed(&p, MS(t), FRAME, true, 6500, 2500)) {
                at = t - 1000 + FRAME;
            }
        }
        expect("echo-gate: a person clearly above the held echo still fires at BARGE_HOLD_MS", at == BARGE_HOLD_MS);

        memset(&p, 0, sizeof(p));
        barge_reset(&p, -MS(BARGE_ARM_MS));
        int confirmed_at = -1;
        int heard_at = -1;
        for (int t = 1000; t < 1200; t += FRAME) {
            barge_feed(&p, MS(t), FRAME, true, 6000, 2000);
            if (heard_at < 0 && barge_heard_person(&p, MS(t))) {
                heard_at = t - 1000 + FRAME;
            }
            if (confirmed_at < 0 && barge_person_confirmed(&p, MS(t))) {
                confirmed_at = t - 1000 + FRAME;
            }
        }
        expect("echo-gate: one qualifying frame is heard but not yet confirmed", heard_at == FRAME);
        expect("echo-gate: the person is confirmed at BARGE_SERVER_RUN_MS of run", confirmed_at == BARGE_SERVER_RUN_MS);
        expect("echo-gate: null detector confirms nothing", !barge_person_confirmed(NULL, MS(1)));
    }

    {
        barge_t u;
        memset(&u, 0, sizeof(u));
        int flipped = 0;
        int64_t t = 1000;
        for (int k = 0; k < 20; k++, t += FRAME) {
            flipped |= barge_user_speech(&u, MS(t), FRAME, true, false, true, false, 120, 2719);
        }
        expect("reclassify: residual echo while the speaker still plays is not the person", !flipped);
        for (int k = 0; k < 10; k++, t += FRAME) {
            flipped |= barge_user_speech(&u, MS(t), FRAME, true, false, true, true, 9000, 0);
        }
        expect("reclassify: nothing in the drain block or echo tail is the person", !flipped);
        for (int k = 0; k < 10; k++, t += FRAME) {
            flipped |= barge_user_speech(&u, MS(t), FRAME, true, true, false, false, 9000, 0);
        }
        expect("reclassify: nothing the uplink guard holds back is the person", !flipped);
        for (int k = 0; k < 10; k++, t += FRAME) {
            flipped |= barge_user_speech(&u, MS(t), FRAME, false, false, true, false, 9000, 2000);
        }
        expect("reclassify: no VAD speech is not the person", !flipped);

        memset(&u, 0, sizeof(u));
        t = 1000;
        int at = -1;
        for (int k = 0; k < 20 && at < 0; k++, t += FRAME) {
            if (barge_user_speech(&u, MS(t), FRAME, true, false, true, false, 7000, 2500)) {
                at = (k + 1) * FRAME;
            }
        }
        expect("reclassify: speech clearly above the playing echo is the person after BARGE_SERVER_RUN_MS",
               at == BARGE_SERVER_RUN_MS);

        memset(&u, 0, sizeof(u));
        t = 1000;
        int burst = 0;
        for (int k = 0; k < 30; k++, t += FRAME) {
            int loud = (k % 4) < 2;
            burst |= barge_user_speech(&u, MS(t), FRAME, true, false, true, false, loud ? 140 : 80, 2500);
        }
        expect("reclassify: short echo bursts over the held reference are not the person", !burst);

        memset(&u, 0, sizeof(u));
        expect("reclassify: after playback and its tail, VAD speech is the person at once",
               barge_user_speech(&u, MS(5000), FRAME, true, false, false, false, 1200, 0));
        expect("reclassify: null detector", !barge_user_speech(NULL, MS(1), FRAME, true, false, false, false, 9000, 0));
    }

    if (g_failed) {
        fprintf(stderr, "%d barge checks failed\n", g_failed);
        return 1;
    }
    printf("barge checks passed\n");
    return 0;
}
