#include "preroll.h"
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

static int is_run(const int16_t *v, size_t n, int16_t first)
{
    for (size_t i = 0; i < n; i++) {
        if (v[i] != (int16_t)(first + (int16_t)i)) {
            return 0;
        }
    }
    return 1;
}

int main(void)
{
    int16_t buf[100];
    int16_t out[200];
    int16_t src[512];
    preroll_t r;
    for (int i = 0; i < 512; i++) {
        src[i] = (int16_t)i;
    }

    preroll_init(&r, buf, 100);
    expect("empty ring gives no pre-roll", preroll_tail(&r, 50, out, 200) == 0);

    preroll_write(&r, src, 30);
    expect("short history returns what exists", preroll_tail(&r, 50, out, 200) == 30 && is_run(out, 30, 0));
    expect("tail is the newest samples", preroll_tail(&r, 10, out, 200) == 10 && is_run(out, 10, 20));

    /* Write in AFE-sized pieces past the end so the ring wraps. */
    preroll_init(&r, buf, 100);
    for (int off = 0; off < 512; off += 32) {
        size_t n = (size_t)(512 - off) < 32 ? (size_t)(512 - off) : 32;
        preroll_write(&r, src + off, n);
    }
    expect("wrapped ring keeps cap samples", r.count == 100);
    expect("wrapped tail is oldest-first and contiguous",
           preroll_tail(&r, 100, out, 200) == 100 && is_run(out, 100, 412));
    expect("partial wrapped tail", preroll_tail(&r, 37, out, 200) == 37 && is_run(out, 37, 475));
    expect("tail honours out_cap with the newest samples", preroll_tail(&r, 100, out, 5) == 5 && is_run(out, 5, 507));

    /* One write larger than the ring. */
    preroll_init(&r, buf, 100);
    preroll_write(&r, src, 3);
    preroll_write(&r, src, 250);
    expect("oversized write keeps the newest cap", preroll_tail(&r, 100, out, 200) == 100 && is_run(out, 100, 150));
    preroll_write(&r, src + 250, 10);
    expect("write after oversized one appends", preroll_tail(&r, 12, out, 200) == 12 && is_run(out, 12, 248));

    /* Wake ordering: the frame that fired the wake is pushed live, so the
     * pre-roll taken at detection must not already hold it. */
    preroll_init(&r, buf, 100);
    preroll_write(&r, src, 64);          /* frames before detection */
    size_t got = preroll_tail(&r, 40, out, 200);
    preroll_write(&r, src + 64, 32);     /* detection frame, pushed live */
    expect("pre-roll at wake excludes the live frame", got == 40 && is_run(out, 40, 24));

    preroll_reset(&r);
    expect("reset empties the ring", preroll_tail(&r, 10, out, 200) == 0);
    preroll_init(&r, NULL, 100);
    preroll_write(&r, src, 10);
    expect("null buffer is inert", preroll_tail(&r, 10, out, 200) == 0);

    /* preroll_range: a window that ends before the newest samples. */
    {
        int16_t rbuf[100];
        int16_t seq[250];
        for (int i = 0; i < 250; i++) {
            seq[i] = (int16_t)i;
        }
        preroll_init(&r, rbuf, 100);
        preroll_write(&r, seq, 250); /* holds 150..249, wrapped */
        expect("range with no skip is the tail", preroll_range(&r, 0, 10, out, 200) == 10 && is_run(out, 10, 240));
        expect("range skips the newest", preroll_range(&r, 30, 20, out, 200) == 20 && is_run(out, 20, 200));
        expect("range across the wrap", preroll_range(&r, 5, 90, out, 200) == 90 && is_run(out, 90, 155));
        expect("range clips to the ring", preroll_range(&r, 50, 80, out, 200) == 50 && is_run(out, 50, 150));
        expect("range past the ring is empty", preroll_range(&r, 100, 10, out, 200) == 0);
    }

    /* Wake plan, in 16 kHz samples with the firmware's limits. */
#define S(ms) ((size_t)(ms) * 16u)
#define PLAN(o) preroll_wake_plan((o), S(CONVO_PREROLL_MS), S(CONVO_PREROLL_LEAD_MS), S(CONVO_PREROLL_MAX_MS), \
                                  S(CONVO_PREROLL_STALE_MS), S(CONVO_WAKE_PHRASE_MAX_MS),                    \
                                  S(CONVO_WAKE_TALKING_MS), S(CONVO_WAKE_KEEP_QUIET_MS))
    {
        preroll_onset_t o;
        /* "hey grok" (600 ms), then MultiNet matches 440 ms into the pause. */
        preroll_onset_init(&o);
        preroll_onset_feed(&o, S(2000), false, S(CONVO_PREROLL_GAP_MS));
        for (int i = 0; i < 600 / 20; i++) {
            preroll_onset_feed(&o, S(20), true, S(CONVO_PREROLL_GAP_MS));
        }
        for (int i = 0; i < 440 / 20; i++) {
            preroll_onset_feed(&o, S(20), false, S(CONVO_PREROLL_GAP_MS));
        }
        preroll_wake_plan_t p = PLAN(&o);
        expect("bare wake phrase holds for speech", p.hold);
        expect("bare wake phrase keeps all of it plus the lead",
               p.send == S(600) + S(CONVO_PREROLL_LEAD_MS) + S(CONVO_WAKE_KEEP_QUIET_MS));
        expect("the pause after the phrase is left out", p.skip == S(440) - S(CONVO_WAKE_KEEP_QUIET_MS));
        expect("what goes up ends well under server_vad silence", CONVO_WAKE_KEEP_QUIET_MS * 2 < CONVO_VAD_SILENCE_MS);
        size_t old_way = preroll_onset_want(&o, S(CONVO_PREROLL_MS), S(CONVO_PREROLL_LEAD_MS),
                                            S(CONVO_PREROLL_MAX_MS), S(CONVO_PREROLL_STALE_MS));
        expect("the onset-only pre-roll ends on 440 ms of quiet", old_way == S(600) + S(CONVO_PREROLL_LEAD_MS) + S(440));

        /* One breath: "hey grok, what time is it" (1.8 s), matched 300 ms after. */
        preroll_onset_init(&o);
        preroll_onset_feed(&o, S(2000), false, S(CONVO_PREROLL_GAP_MS));
        for (int i = 0; i < 1800 / 20; i++) {
            preroll_onset_feed(&o, S(20), true, S(CONVO_PREROLL_GAP_MS));
        }
        for (int i = 0; i < 300 / 20; i++) {
            preroll_onset_feed(&o, S(20), false, S(CONVO_PREROLL_GAP_MS));
        }
        p = PLAN(&o);
        size_t want = preroll_onset_want(&o, S(CONVO_PREROLL_MS), S(CONVO_PREROLL_LEAD_MS),
                                         S(CONVO_PREROLL_MAX_MS), S(CONVO_PREROLL_STALE_MS));
        expect("one breath goes up exactly as before", !p.hold && p.skip == 0 && p.send == want);

        /* Still talking at the match: as before, no hold. */
        preroll_onset_init(&o);
        for (int i = 0; i < 700 / 20; i++) {
            preroll_onset_feed(&o, S(20), true, S(CONVO_PREROLL_GAP_MS));
        }
        preroll_onset_feed(&o, S(20), false, S(CONVO_PREROLL_GAP_MS));
        p = PLAN(&o);
        expect("speech going at the match is not held", !p.hold && p.skip == 0);

        /* No burst (tap-free wake with nothing heard): the minimum. */
        preroll_onset_init(&o);
        preroll_onset_feed(&o, S(3000), false, S(CONVO_PREROLL_GAP_MS));
        p = PLAN(&o);
        expect("no burst takes the minimum, no hold", !p.hold && p.skip == 0 && p.send == S(CONVO_PREROLL_MS));
    }

    /* Wake hold: quiet frames wait, speech releases a short lookback. */
    {
        wake_hold_t h;
        wake_hold_start(&h, S(CONVO_WAKE_HOLD_MAX_MS));
        size_t sent = 0;
        for (int i = 0; i < 25; i++) {
            sent += wake_hold_feed(&h, S(20), false, S(CONVO_PREROLL_LEAD_MS));
        }
        expect("held quiet is not sent", sent == 0 && h.active);
        size_t first = wake_hold_feed(&h, S(20), true, S(CONVO_PREROLL_LEAD_MS));
        expect("speech sends the lead and the frame", first == S(CONVO_PREROLL_LEAD_MS) + S(20) && !h.active);
        expect("after release frames flow", wake_hold_feed(&h, S(20), false, S(CONVO_PREROLL_LEAD_MS)) == S(20));

        wake_hold_start(&h, S(CONVO_WAKE_HOLD_MAX_MS));
        (void)wake_hold_feed(&h, S(20), false, S(CONVO_PREROLL_LEAD_MS));
        expect("early speech sends only what was held", wake_hold_feed(&h, S(20), true, S(CONVO_PREROLL_LEAD_MS)) == S(40));

        wake_hold_start(&h, S(CONVO_WAKE_HOLD_MAX_MS));
        size_t quiet = 0;
        int frames = 0;
        while (h.active && frames < 1000) {
            quiet += wake_hold_feed(&h, S(20), false, S(CONVO_PREROLL_LEAD_MS));
            frames++;
        }
        expect("a bare hey grok stops holding at the cap", !h.active && frames * 20 <= CONVO_WAKE_HOLD_MAX_MS + 20);
        expect("the cap sends everything it held, not only the last frame", quiet == (size_t)frames * S(20));
        expect("idle hold passes frames through", wake_hold_feed(&h, S(20), true, S(CONVO_PREROLL_LEAD_MS)) == S(20));
    }

    /* Echo catch: guard drops, speech it ends on is caught up. */
    {
        echo_catch_t c;
        echo_catch_init(&c);
        size_t sent = 0;
        for (int i = 0; i < 30; i++) { /* reply drain, Groky talking, VAD on echo */
            sent += echo_catch_feed(&c, S(20), true, true, true, S(CONVO_PREROLL_LEAD_MS));
        }
        expect("guarded frames are dropped", sent == 0);
        for (int i = 0; i < 10; i++) { /* speaker quiet, room quiet */
            sent += echo_catch_feed(&c, S(20), true, false, false, S(CONVO_PREROLL_LEAD_MS));
        }
        for (int i = 0; i < 15; i++) { /* person starts answering inside the tail */
            sent += echo_catch_feed(&c, S(20), true, false, true, S(CONVO_PREROLL_LEAD_MS));
        }
        expect("guarded speech is still dropped while guarded", sent == 0);
        size_t out_n = echo_catch_feed(&c, S(20), false, false, true, S(CONVO_PREROLL_LEAD_MS));
        /* Run 300 ms + lead 300 ms, capped at the 500 ms since the speaker stopped. */
        expect("guard ending on speech sends the caught run and the frame", out_n == S(500) + S(20));
        expect("catch-up never reaches back into playback", out_n <= S(500) + S(20));
        expect("then frames flow one by one", echo_catch_feed(&c, S(20), false, false, true, S(300)) == S(20));

        /* Guard ends in silence: nothing extra. */
        echo_catch_init(&c);
        for (int i = 0; i < 25; i++) {
            (void)echo_catch_feed(&c, S(20), true, false, i < 5, S(CONVO_PREROLL_LEAD_MS));
        }
        expect("guard ending in quiet adds nothing", echo_catch_feed(&c, S(20), false, false, false, S(300)) == S(20));

        /* Speech only while Groky still plays is Groky: not caught. */
        echo_catch_init(&c);
        for (int i = 0; i < 25; i++) {
            (void)echo_catch_feed(&c, S(20), true, true, true, S(CONVO_PREROLL_LEAD_MS));
        }
        expect("echo while the speaker plays is never sent",
               echo_catch_feed(&c, S(20), false, false, true, S(CONVO_PREROLL_LEAD_MS)) == S(20));
    }

    if (g_failed) {
        fprintf(stderr, "%d preroll checks failed\n", g_failed);
        return 1;
    }
    printf("preroll checks passed\n");
    return 0;
}
