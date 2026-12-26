#include "mww_decide.h"

#include <math.h>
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

/* hey_grok_bot.tflite input tensor: int8, scale 0.10196078568696976
 * (26/255), zero point -128. Frontend values are divided by 25.6 in
 * training. */
static int tensor_quant(unsigned value)
{
    double real = (double)value / 25.6;
    long q = lround(real / 0.10196078568696976) - 128;
    if (q < -128) {
        q = -128;
    }
    if (q > 127) {
        q = 127;
    }
    return (int)q;
}

/* Feeds n slices; the model runs on every third (stride 3) and returns
 * prob. Returns how many detections fired. */
static int run(mww_decider_t *d, int *phase, int n, uint8_t prob)
{
    int fired = 0;
    for (int i = 0; i < n; i++) {
        *phase = (*phase + 1) % 3;
        mww_decider_slice(d, *phase == 0, prob);
        if (mww_decider_check(d, NULL)) {
            fired++;
        }
    }
    return fired;
}

/* Slices until the first detection, or -1 within limit. */
static int slices_to_fire(mww_decider_t *d, int *phase, int limit, uint8_t prob)
{
    for (int i = 1; i <= limit; i++) {
        if (run(d, phase, 1, prob) > 0) {
            return i;
        }
    }
    return -1;
}

static void test_quantize(void)
{
    expect("silence is the input minimum", mww_quantize(0) == -128);
    expect("333 is the input midpoint", mww_quantize(333) == 0);
    expect("rounding: 1 stays at -128", mww_quantize(1) == -128);
    expect("rounding: 2 rounds up to -127", mww_quantize(2) == -127);
    expect("the frontend top of about 670 clamps to 127", mww_quantize(670) == 127);
    expect("anything above clamps to 127", mww_quantize(65535) == 127);
    /* ESPHome's integer form, exactly. */
    int esphome_ok = 1;
    int tensor_ok = 1;
    for (unsigned v = 0; v <= 800; v++) {
        long want = ((long)v * 256 + 333) / 666 - 128;
        if (want > 127) {
            want = 127;
        }
        if (mww_quantize((uint16_t)v) != want) {
            esphome_ok = 0;
        }
        int diff = mww_quantize((uint16_t)v) - tensor_quant(v);
        if (diff < -1 || diff > 1) {
            tensor_ok = 0;
        }
    }
    expect("matches ESPHome's (v * 256 + 333) / 666 - 128 for 0..800", esphome_ok);
    expect("within one step of the model's input quantization", tensor_ok);

    uint16_t in[MWW_FEATURE_SIZE];
    int8_t out[MWW_FEATURE_SIZE];
    for (int i = 0; i < MWW_FEATURE_SIZE; i++) {
        in[i] = (uint16_t)(i * 17);
    }
    mww_quantize_slice(in, MWW_FEATURE_SIZE, out);
    int same = 1;
    for (int i = 0; i < MWW_FEATURE_SIZE; i++) {
        same &= out[i] == mww_quantize(in[i]);
    }
    expect("a slice quantizes each channel", same);
}

static void test_cutoff(void)
{
    expect("0.53 is 135/255 as ESPHome stores it", mww_cutoff_u8(530) == 135);
    expect("cutoff 0 is 0", mww_cutoff_u8(0) == 0);
    expect("cutoff 1.0 is 255", mww_cutoff_u8(1000) == 255);
    expect("negative cutoff clamps to 0", mww_cutoff_u8(-5) == 0);
    expect("cutoff above 1.0 clamps to 255", mww_cutoff_u8(2000) == 255);
    expect("255 reads as 1000/1000", mww_prob_milli(255) == 1000);
    expect("0 reads as 0", mww_prob_milli(0) == 0);
    expect("135 reads as 529/1000", mww_prob_milli(135) == 529);
    expect("out-of-range reads as 1000", mww_prob_milli(999) == 1000);
}

static void test_stride(void)
{
    mww_stride_t s;
    int8_t input[3 * MWW_FEATURE_SIZE];
    int8_t a[MWW_FEATURE_SIZE];
    int8_t b[MWW_FEATURE_SIZE];
    int8_t c[MWW_FEATURE_SIZE];
    memset(a, 1, sizeof(a));
    memset(b, 2, sizeof(b));
    memset(c, 3, sizeof(c));
    memset(input, 0, sizeof(input));
    expect("stride 0 is rejected", !mww_stride_init(&s, 0));
    expect("a rejected stride never runs", !mww_stride_push(&s, input, a));
    expect("stride above the max is rejected", !mww_stride_init(&s, MWW_STRIDE_MAX + 1));
    expect("stride 3 is accepted", mww_stride_init(&s, 3));
    expect("first slice: wait", !mww_stride_push(&s, input, a));
    expect("second slice: wait", !mww_stride_push(&s, input, b));
    expect("third slice: run", mww_stride_push(&s, input, c));
    expect("rows are in arrival order", input[0] == 1 && input[MWW_FEATURE_SIZE] == 2 &&
                                            input[2 * MWW_FEATURE_SIZE] == 3 &&
                                            input[3 * MWW_FEATURE_SIZE - 1] == 3);
    expect("next run needs three new slices", !mww_stride_push(&s, input, c) && !mww_stride_push(&s, input, b) &&
                                                  mww_stride_push(&s, input, a));
    expect("the next window overwrote every row", input[0] == 3 && input[MWW_FEATURE_SIZE] == 2 &&
                                                      input[2 * MWW_FEATURE_SIZE] == 1);
    mww_stride_push(&s, input, a);
    mww_stride_reset(&s);
    expect("reset starts a fresh stride", !mww_stride_push(&s, input, b) && !mww_stride_push(&s, input, b) &&
                                              mww_stride_push(&s, input, b));
    expect("stride 1 runs every slice", mww_stride_init(&s, 1) && mww_stride_push(&s, input, a) &&
                                            mww_stride_push(&s, input, a));
}

static void test_decider(void)
{
    mww_decider_t d;
    int phase = 0;
    mww_event_t ev;

    mww_decider_init(&d, 530, 5, 2000);
    expect("init: window 5, cutoff 135, cooldown 200 slices", d.window == 5 && d.cutoff == 135 && d.cooldown == 200);
    expect("init holds detection for the warm-up", d.ignore == -MWW_WARMUP_SLICES);

    /* Warm-up: loud from the first slice never fires, because the hold-off
     * only counts down under the cutoff. */
    expect("no detection while the model warms up on a loud start", run(&d, &phase, 600, 255) == 0);
    expect("a fresh window is not a detection without new data", !mww_decider_check(&d, NULL));

    mww_decider_init(&d, 530, 5, 2000);
    phase = 0;
    expect("99 quiet slices: still warming up", run(&d, &phase, 99, 0) == 0 && d.ignore == -1);
    expect("the 100th quiet slice ends the warm-up", run(&d, &phase, 1, 0) == 0 && d.ignore == 0);
    /* The next inference lands within 3 slices; 3 inferences of 255 make
     * a sum of 765 > 675, the second only 510. */
    int at = slices_to_fire(&d, &phase, 30, 255);
    expect("fires on the third loud inference (7..9 slices)", at >= 7 && at <= 9);

    /* After a detection the window is clear and the cooldown runs. */
    expect("window cleared on detection", d.probs[0] == 0 && d.probs[4] == 0);
    expect("cooldown armed: 2000 ms is 200 slices", d.ignore == -200);
    expect("the same word heard on does not fire again", run(&d, &phase, 300, 255) == 0);
    /* Only the slices before the first loud inference counted down. */
    int held = d.ignore;
    expect("a loud tail holds the cooldown", held >= -200 && held <= -197);
    /* The newest probability stays loud until the next inference (up to
     * 3 slices), then each quiet slice counts. */
    int quiet = 0;
    while (d.ignore < -1 && quiet < 400) {
        run(&d, &phase, 1, 0);
        quiet++;
    }
    expect("quiet counts the cooldown down one slice at a time", quiet >= -held - 1 && quiet <= -held + 2);
    expect("loud right at the end of the cooldown still waits", run(&d, &phase, 1, 255) == 0);
    expect("then it fires again", slices_to_fire(&d, &phase, 30, 255) > 0);

    /* Strictly above: an average equal to the cutoff does not fire. */
    mww_decider_init(&d, 530, 5, 0);
    phase = 0;
    run(&d, &phase, 100, 0);
    expect("average exactly at the cutoff does not fire", run(&d, &phase, 60, 135) == 0);
    mww_decider_slice(&d, true, 136);
    expect("one point over the cutoff fires", mww_decider_check(&d, &ev));
    expect("event reports sum, average, max and cutoff",
           ev.detected && ev.sum == 676 && ev.avg == 135 && ev.max == 136 && ev.latest == 136 && ev.cutoff == 135);

    /* A single spike is averaged away. */
    mww_decider_init(&d, 530, 5, 0);
    phase = 0;
    run(&d, &phase, 100, 0);
    expect("one 255 spike in a window of 5 does not fire", run(&d, &phase, 3, 255) == 0 && run(&d, &phase, 30, 0) == 0);
    mww_decider_check(&d, &ev);
    expect("event without detection still reports the window", !ev.detected && ev.sum == 0);

    /* Cooldown never undercuts the warm-up; it rounds up to a slice. */
    mww_decider_init(&d, 530, 5, 0);
    expect("cooldown 0 still waits the 100-slice warm-up", d.cooldown == MWW_WARMUP_SLICES);
    mww_decider_init(&d, 530, 5, 2005);
    expect("cooldown rounds up to whole slices", d.cooldown == 201);
    mww_decider_init(&d, 530, 0, 2000);
    expect("window 0 clamps to 1", d.window == 1);
    mww_decider_init(&d, 530, 99, 2000);
    expect("window clamps to the max", d.window == MWW_WINDOW_MAX);

    /* Window 1: one inference over the cutoff fires. */
    mww_decider_init(&d, 530, 1, 0);
    phase = 0;
    run(&d, &phase, 100, 0);
    expect("window 1 fires on one loud inference", slices_to_fire(&d, &phase, 3, 200) > 0);

    /* Reset (session end, mute) clears the window and re-arms warm-up. */
    mww_decider_init(&d, 530, 5, 2000);
    phase = 0;
    run(&d, &phase, 100, 0);
    run(&d, &phase, 6, 255);
    mww_decider_reset(&d);
    int clear = 1;
    for (int i = 0; i < MWW_WINDOW_MAX; i++) {
        clear &= d.probs[i] == 0;
    }
    expect("reset clears every probability", clear && !d.fresh);
    expect("reset re-arms the warm-up", d.ignore == -MWW_WARMUP_SLICES);
    expect("no detection right after a reset", run(&d, &phase, 30, 255) == 0);
}

static void warm_pair(mww_decider_t *a, mww_decider_t *b)
{
    mww_decider_init(a, 530, 5, 2000);
    mww_decider_init(b, 530, 5, 2000);
    for (int i = 0; i < MWW_WARMUP_SLICES; i++) {
        mww_decider_slice(a, i % 3 == 0, 0);
        mww_decider_slice(b, i % 3 == 0, 0);
    }
}

static int run_pair(mww_decider_t *a, mww_decider_t *b, int n, uint8_t pa, uint8_t pb, int *fired)
{
    mww_decider_t *d[2] = {a, b};
    mww_event_t ev[2];
    int first = -1;
    *fired = 0;
    for (int i = 0; i < n; i++) {
        mww_decider_slice(a, i % 3 == 0, pa);
        mww_decider_slice(b, i % 3 == 0, pb);
        int won = mww_deciders_check(d, 2, ev);
        if (won >= 0) {
            (*fired)++;
            if (first < 0) {
                first = won;
            }
        }
    }
    return first;
}

static int held(const mww_decider_t *d)
{
    int clear = 1;
    for (int i = 0; i < MWW_WINDOW_MAX; i++) {
        clear &= d->probs[i] == 0;
    }
    return clear && !d->fresh && d->ignore == -d->cooldown;
}

static void test_pair(void)
{
    mww_decider_t a;
    mww_decider_t b;
    mww_decider_t *d[2] = {&a, &b};
    mww_event_t ev[2];
    int fired = 0;

    warm_pair(&a, &b);
    expect("quiet pair: no hit", run_pair(&a, &b, 60, 0, 0, &fired) == -1 && fired == 0);
    expect("the first model alone wakes", run_pair(&a, &b, 12, 255, 0, &fired) == 0 && fired == 1);

    warm_pair(&a, &b);
    expect("the second model alone wakes", run_pair(&a, &b, 12, 0, 255, &fired) == 1 && fired == 1);

    for (int winner = 0; winner < 2; winner++) {
        warm_pair(&a, &b);
        mww_decider_t *w = d[winner];
        mww_decider_t *o = d[1 - winner];
        for (int i = 0; i < 4; i++) {
            mww_decider_slice(o, true, 100);
        }
        for (int i = 0; i < 3; i++) {
            mww_decider_slice(w, true, 255);
        }
        expect("a hit on either model names it", mww_deciders_check(d, 2, ev) == winner);
        expect("and holds both in the cooldown with clear windows", held(&a) && held(&b));
        run_pair(&a, &b, 150, winner == 0 ? 0 : 255, winner == 0 ? 255 : 0, &fired);
        expect("the other model cannot fire a duplicate wake", fired == 0);
    }

    warm_pair(&a, &b);
    expect("both on one slice: one hit, the first model", run_pair(&a, &b, 12, 255, 255, &fired) == 0 && fired == 1);
    expect("both held after a tie", a.ignore < 0 && b.ignore < 0);

    warm_pair(&a, &b);
    run_pair(&a, &b, 12, 255, 0, &fired);
    mww_decider_reset(&a);
    mww_decider_reset(&b);
    expect("reset re-arms the warm-up in both", a.ignore == -MWW_WARMUP_SLICES && b.ignore == -MWW_WARMUP_SLICES);
}

static void warm_cutoffs(mww_decider_t *bot, mww_decider_t *groky)
{
    mww_decider_init(bot, 530, 5, 2000);
    mww_decider_init(groky, 400, 5, 2000);
    for (int i = 0; i < MWW_WARMUP_SLICES; i++) {
        mww_decider_slice(bot, i % 3 == 0, 0);
        mww_decider_slice(groky, i % 3 == 0, 0);
    }
}

static void test_pair_cutoffs(void)
{
    mww_decider_t bot;
    mww_decider_t groky;
    int fired = 0;
    uint8_t p45 = (uint8_t)(45 * 255 / 100);

    expect("0.40 is 102/255 as ESPHome stores it", mww_cutoff_u8(400) == 102);
    warm_cutoffs(&bot, &groky);
    expect("each model keeps its own cutoff", bot.cutoff == 135 && groky.cutoff == 102);
    expect("a 0.45 score wakes the model whose cutoff is 0.40",
           run_pair(&bot, &groky, 30, 0, p45, &fired) == 1 && fired == 1);
    warm_cutoffs(&bot, &groky);
    expect("a 0.45 score stays under a 0.53 cutoff",
           run_pair(&bot, &groky, 30, p45, 0, &fired) == -1 && fired == 0);
    warm_cutoffs(&bot, &groky);
    expect("a 0.37 score is not enough over a 0.40 cutoff",
           run_pair(&bot, &groky, 30, 0, (uint8_t)(37 * 255 / 100), &fired) == -1 && fired == 0);
    warm_cutoffs(&bot, &groky);
    expect("a score over 0.53 still wakes the 0.53 model",
           run_pair(&bot, &groky, 30, 160, 0, &fired) == 0 && fired == 1);
}

static void test_three(void)
{
    mww_decider_t a;
    mww_decider_t b;
    mww_decider_t c;
    mww_decider_t *d[3] = {&a, &b, &c};
    mww_event_t ev[3];

    mww_decider_init(&a, 800, 5, 2000);
    mww_decider_init(&b, 800, 5, 2000);
    mww_decider_init(&c, 800, 5, 2000);
    for (int i = 0; i < MWW_WARMUP_SLICES; i++) {
        mww_decider_slice(&a, i % 3 == 0, 0);
        mww_decider_slice(&b, i % 3 == 0, 0);
        mww_decider_slice(&c, i % 3 == 0, 0);
    }
    for (int i = 0; i < 5; i++) {
        mww_decider_slice(&a, true, 0);
        mww_decider_slice(&b, true, 0);
        mww_decider_slice(&c, true, 255);
    }
    expect("the third model alone wakes", mww_deciders_check(d, 3, ev) == 2);
    expect("a hit holds all three models", held(&a) && held(&b) && held(&c));
}

static void test_diag(void)
{
    mww_diag_t g;
    mww_diag_init(&g);
    uint8_t floor = mww_cutoff_u8(300);
    expect("quiet scores log nothing", !mww_diag_note(&g, 0, 10, 5, floor, 1000));
    expect("an elevated score logs", mww_diag_note(&g, 10, 120, 40, floor, 1000));
    expect("the line carries the peaks", g.peak == 120 && g.peak_avg == 40);
    expect("within the interval: no line", !mww_diag_note(&g, 500, 200, 90, floor, 1000));
    expect("within the interval: no line again", !mww_diag_note(&g, 900, 100, 20, floor, 1000));
    expect("after the interval the peak since the last line logs",
           mww_diag_note(&g, 1010, 10, 5, floor, 1000) && g.peak == 200 && g.peak_avg == 90);
    expect("the peaks restart after a line", !mww_diag_note(&g, 2500, 10, 5, floor, 1000) && g.peak == 10);
    mww_diag_init(&g);
    g.logged = true;
    g.last_ms = 0xFFFFFF00u;
    expect("the millisecond clock may wrap", mww_diag_note(&g, 0x00000400u, 200, 100, floor, 1000));
    mww_diag_init(&g);
    expect("only a perfect score reaches floor 255", !mww_diag_note(&g, 0, 254, 254, mww_cutoff_u8(1000), 1000));
}

static int phrase_across_close(int close_at, int phrase_at, bool keep_feeding)
{
    mww_decider_t d;
    mww_decider_init(&d, 530, 5, 2000);
    mww_gate_t gate = MWW_GATE_PAUSE;
    int fired = -1;
    for (int i = 0; i < 1000; i++) {
        bool busy = i < close_at;
        mww_gate_t now = mww_gate(false, busy, keep_feeding);
        if (mww_gate_resets(gate, now)) {
            mww_decider_reset(&d);
        }
        gate = now;
        if (now == MWW_GATE_PAUSE) {
            continue;
        }
        uint8_t prob = i >= phrase_at && i < phrase_at + 60 ? 200 : 0;
        mww_decider_slice(&d, i % 3 == 0, prob);
        if (mww_decider_check(&d, NULL) && fired < 0) {
            fired = i;
        }
    }
    return fired;
}

static void test_gate(void)
{
    expect("idle and live: a detection opens a capture", mww_gate(false, false, false) == MWW_GATE_WAKE);
    expect("muted pauses it", mww_gate(true, false, false) == MWW_GATE_PAUSE &&
                                  mww_gate(true, true, true) == MWW_GATE_PAUSE);
    expect("thinking, speaking or a first listen pause it", mww_gate(false, true, false) == MWW_GATE_PAUSE);
    expect("a follow-up window keeps it fed", mww_gate(false, true, true) == MWW_GATE_LISTEN);
    expect("a pause ending restarts it clean", mww_gate_resets(MWW_GATE_PAUSE, MWW_GATE_WAKE) &&
                                                   mww_gate_resets(MWW_GATE_PAUSE, MWW_GATE_LISTEN));
    expect("the follow-up window closing keeps it warm", !mww_gate_resets(MWW_GATE_LISTEN, MWW_GATE_WAKE));
    expect("no restart while it keeps running", !mww_gate_resets(MWW_GATE_WAKE, MWW_GATE_WAKE) &&
                                                    !mww_gate_resets(MWW_GATE_LISTEN, MWW_GATE_LISTEN) &&
                                                    !mww_gate_resets(MWW_GATE_WAKE, MWW_GATE_PAUSE));
    expect("a phrase spoken across the follow-up close is heard", phrase_across_close(400, 395, true) >= 400);
    expect("paused through the window the same phrase was lost", phrase_across_close(400, 395, false) < 0);
}

int main(void)
{
    test_quantize();
    test_cutoff();
    test_stride();
    test_decider();
    test_pair();
    test_pair_cutoffs();
    test_three();
    test_diag();
    test_gate();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
