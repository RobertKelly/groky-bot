#include "barge.h"
#include "command_gate.h"
#include "touch_gesture.h"
#include "voice_turn.h"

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
#define VAD_LAG_MS 128

int main(void)
{
    barge_t b;
    memset(&b, 0, sizeof(b));
    barge_reset(&b, -MS(BARGE_ARM_MS));
    int fired = 0;
    for (int t = 1000; t < 5000; t += FRAME) {
        bool word = ((t - 1000) % 900) < 550;
        barge_note_playback(&b, MS(t), true, -1);
        fired |= barge_feed(&b, MS(t), FRAME, true, word ? 110 : 70, word ? 2800 : 400);
    }
    expect("echo-only playback never barges", !fired);
    expect("echo-only playback is never the person", !barge_heard_person(&b, MS(4960)));

    memset(&b, 0, sizeof(b));
    barge_reset(&b, -MS(BARGE_ARM_MS));
    for (int t = 0; t < 1000; t += FRAME) {
        barge_note_playback(&b, MS(t), true, -1);
        barge_feed(&b, MS(t), FRAME, false, 90, 2600);
    }
    int onset = 1000;
    int fire_at = -1;
    for (int t = 0; t < 800 && fire_at < 0; t += FRAME) {
        bool vad = t >= VAD_LAG_MS;
        barge_note_playback(&b, MS(onset + t), true, -1);
        if (barge_feed(&b, MS(onset + t), FRAME, vad, vad ? 620 : 90, 2600)) {
            fire_at = t;
        }
    }
    expect("user speech over echo barges", fire_at >= 0);
    expect("user speech over echo barges within ~300 ms", fire_at >= 0 && fire_at <= 300);

    expect("stop during reply cancels", voice_turn_on_stop(VOICE_PHASE_SPEAKING) == VOICE_ACT_CANCEL);
    expect("stop phrase is an end phrase", voice_turn_is_end_phrase("stop") && voice_turn_is_end_phrase("Stop."));
    expect("stop during reply at 0.50 with AEC speech",
           command_gate_speech(COMMAND_ID_STOP, 0.50f, true, true) == COMMAND_ACT_STOP);
    expect("echo stop without AEC speech stays gated",
           command_gate_speech(COMMAND_ID_STOP, 0.50f, true, false) == COMMAND_ACT_NONE);
    expect("end phrase while speaking cancels",
           voice_turn_on_end_phrase(VOICE_PHASE_SPEAKING) == VOICE_ACT_CANCEL);

    memset(&b, 0, sizeof(b));
    barge_reset(&b, MS(2000) - MS(BARGE_ARM_MS));
    int think_at = -1;
    for (int t = 0; t < 400 && think_at < 0; t += FRAME) {
        bool vad = t >= VAD_LAG_MS;
        if (barge_feed(&b, MS(2000 + t), FRAME, vad, vad ? 700 : 40, 0)) {
            think_at = t;
        }
    }
    expect("barge in THINKING fires", think_at >= 0);
    expect("barge in THINKING cancels within ~300 ms", think_at >= 0 && think_at <= 300);
    tg_tap_ctx_t tap;
    memset(&tap, 0, sizeof(tap));
    tap.phase = 2;
    expect("thinking tap cancels the reply", tg_resolve_tap(&tap) == TG_TAP_CANCEL_REPLY);
    tap.phase = 3;
    expect("speaking tap cancels the reply", tg_resolve_tap(&tap) == TG_TAP_CANCEL_REPLY);
    tap.phase = 1;
    expect("listening tap ends the turn", tg_resolve_tap(&tap) == TG_TAP_STOP_LISTEN);
    expect("listening stop acts on release", tg_tap_is_instant(TG_TAP_STOP_LISTEN));

    if (g_failed) {
        fprintf(stderr, "%d barge-reply checks failed\n", g_failed);
        return 1;
    }
    printf("barge-reply checks passed\n");
    return 0;
}
