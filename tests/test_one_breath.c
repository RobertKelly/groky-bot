/* One-breath wake capture. MultiNet reports "hey grok" only after
 * the whole utterance ends, so "hey grok, what time is it" said in one
 * breath was over before capture opened and a 240 ms pre-roll held only
 * the quiet after it. This replays that timeline through the real ring and
 * onset tracker, frame by frame, the way wake_word.c feeds them. */
#include "convo.h"
#include "preroll.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE 16000
#define FRAME 512 /* AFE fetch frame, 32 ms */
#define SPEECH 1111
/* The AFE VAD flags speech after its minimum speech run. */
#define VAD_LATE_MS 128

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

static size_t ms(int v)
{
    return (size_t)RATE * (size_t)v / 1000u;
}

typedef struct {
    int speech; /* 1 speech, 0 silence */
    int ms;
} seg_t;

typedef struct {
    size_t pre;          /* pre-roll samples taken at the wake */
    size_t total;        /* samples written before the wake */
    size_t first_speech; /* index of the first speech sample of the last burst group */
    int has_first;       /* pre-roll holds that sample */
} run_t;

/* Plays segs, then fires the wake at the end, as the wake loop does:
 * pre-roll taken before the live frame is written. */
static run_t run(const seg_t *segs, int nseg, size_t burst_start_seg)
{
    static int16_t ring_buf[16000 * CONVO_PREROLL_RING_MS / 1000];
    static int16_t out[16000 * CONVO_PREROLL_RING_MS / 1000];
    preroll_t ring;
    preroll_onset_t onset;
    preroll_init(&ring, ring_buf, sizeof(ring_buf) / sizeof(ring_buf[0]));
    preroll_onset_init(&onset);

    size_t total = 0;
    size_t first_speech = 0;
    size_t vad_on_at = 0;
    int16_t frame[FRAME];
    size_t frame_fill = 0;
    int frame_vad = 0;
    for (int s = 0; s < nseg; s++) {
        size_t n = ms(segs[s].ms);
        if ((size_t)s == burst_start_seg) {
            first_speech = total;
        }
        if (segs[s].speech) {
            vad_on_at = total + ms(VAD_LATE_MS);
        }
        for (size_t i = 0; i < n; i++) {
            frame[frame_fill++] = segs[s].speech ? SPEECH : 0;
            if (segs[s].speech && total >= vad_on_at) {
                frame_vad = 1;
            }
            total++;
            if (frame_fill == FRAME) {
                preroll_write(&ring, frame, FRAME);
                preroll_onset_feed(&onset, FRAME, frame_vad != 0, ms(CONVO_PREROLL_GAP_MS));
                frame_fill = 0;
                frame_vad = 0;
            }
        }
    }
    total -= frame_fill; /* a partial frame is the live one, not in the ring */
    size_t want = preroll_onset_want(&onset, ms(CONVO_PREROLL_MS), ms(CONVO_PREROLL_LEAD_MS),
                                     ms(CONVO_PREROLL_MAX_MS), ms(CONVO_PREROLL_STALE_MS));
    size_t got = preroll_tail(&ring, want, out, sizeof(out) / sizeof(out[0]));
    run_t r = {got, total, first_speech, 0};
    if (total - got <= first_speech && first_speech < total) {
        r.has_first = out[first_speech - (total - got)] == SPEECH &&
                      (first_speech == total - got || out[first_speech - (total - got) - 1] == 0);
    }
    return r;
}

int main(void)
{
    /* Quiet room, "hey grok, what time is it" in one breath
     * with a comma pause, MultiNet fires ~480 ms after the last word. */
    {
        seg_t segs[] = {{0, 2000}, {1, 600}, {0, 250}, {1, 900}, {0, 480}};
        run_t r = run(segs, 5, 1);
        expect("one breath: pre-roll reaches the first word", r.has_first);
        expect("one breath: well over 240 ms", r.pre > ms(1500));
        expect("one breath: little idle room before the onset",
               r.total - r.pre >= r.first_speech - ms(CONVO_PREROLL_LEAD_MS + 40));
        expect("one breath: 240 ms alone would have missed it", r.total - ms(240) > r.first_speech);
    }
    /* One-breath utterances of 1.5, 2.0 and 2.5 s, detection up to 1 s late. */
    {
        int lens[] = {1500, 2000, 2500};
        int lates[] = {300, 600, 1000};
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                seg_t segs[] = {{0, 1500}, {1, lens[i]}, {0, lates[j]}};
                run_t r = run(segs, 3, 1);
                char name[96];
                snprintf(name, sizeof(name), "%d ms utterance, wake %d ms after: whole phrase kept", lens[i], lates[j]);
                expect(name, r.has_first);
            }
        }
    }
    /* Words separated by pauses shorter than the gap stay one burst. */
    {
        seg_t segs[] = {{0, 1000}, {1, 400}, {0, 300}, {1, 500}, {0, 400}, {1, 600}, {0, 500}};
        expect("short pauses do not split the burst", run(segs, 7, 1).has_first);
    }
    /* "hey grok" ... long pause: only the latest burst, not older chatter. */
    {
        seg_t segs[] = {{0, 500}, {1, 1500}, {0, 1500}, {1, 700}, {0, 400}};
        run_t r = run(segs, 5, 3);
        expect("a long pause starts a new burst", r.has_first);
        expect("older speech before a long pause is not sent", r.total - r.pre > ms(500 + 1500 + 1500 - 400));
    }
    /* A wake long after the last speech (a tap-like match): minimum only. */
    {
        seg_t segs[] = {{0, 500}, {1, 800}, {0, 2500}};
        run_t r = run(segs, 3, 1);
        expect("stale burst falls back to CONVO_PREROLL_MS", r.pre == ms(CONVO_PREROLL_MS));
    }
    /* TV talking for 10 s: capped. */
    {
        seg_t segs[] = {{1, 10000}, {0, 400}};
        run_t r = run(segs, 2, 0);
        expect("continuous speech is capped at CONVO_PREROLL_MAX_MS plus the quiet after",
               r.pre == ms(CONVO_PREROLL_MAX_MS) + ms(400) - ms(400) % FRAME);
    }
    /* No speech seen at all. */
    {
        seg_t segs[] = {{0, 3000}};
        expect("no burst: CONVO_PREROLL_MS", run(segs, 1, 0).pre == ms(CONVO_PREROLL_MS));
    }

    {
        static int16_t ring_buf[16000 * CONVO_PREROLL_RING_MS / 1000];
        static int16_t out[16000 * CONVO_PREROLL_RING_MS / 1000];
        int16_t frame[FRAME];
        preroll_t ring;
        wake_hold_t hold;
        size_t sent = 0;
        size_t quiet_speech = 0;
        size_t quiet_sent = 0;
        int frames = 0;
        preroll_init(&ring, ring_buf, sizeof(ring_buf) / sizeof(ring_buf[0]));
        wake_hold_start(&hold, ms(CONVO_WAKE_HOLD_MAX_MS));
        while (hold.active && frames < 1000) {
            int16_t v = (frames >= 10 && frames < 40) ? 25 : 2;
            for (int i = 0; i < FRAME; i++) {
                frame[i] = v;
            }
            if (v == 25) {
                quiet_speech += FRAME;
            }
            preroll_write(&ring, frame, FRAME);
            size_t want = wake_hold_feed(&hold, FRAME, false, ms(CONVO_PREROLL_LEAD_MS));
            if (want > 0) {
                size_t n = preroll_tail(&ring, want, out, sizeof(out) / sizeof(out[0]));
                sent += n;
                for (size_t i = 0; i < n; i++) {
                    quiet_sent += out[i] == 25;
                }
            }
            frames++;
        }
        expect("wake hold timed out without device VAD speech", !hold.active);
        expect("held audio is flushed when the hold times out", sent == (size_t)frames * FRAME);
        expect("quiet speech after a bare wake still reaches the uplink",
               quiet_speech > 0 && quiet_sent == quiet_speech);
        expect("the hold flush fits the pre-roll ring", ms(CONVO_WAKE_HOLD_MAX_MS) + FRAME <= ms(CONVO_PREROLL_RING_MS));
    }

    /* Limits. */
    expect("speech cap covers a 2.5 s phrase plus lead",
           CONVO_PREROLL_MAX_MS >= 2500 + CONVO_PREROLL_LEAD_MS && CONVO_PREROLL_MAX_MS <= 3000);
    expect("ring holds the longest pre-roll", CONVO_PREROLL_TOTAL_MAX_MS <= CONVO_PREROLL_RING_MS &&
                                                  CONVO_BARGE_PREROLL_MS < CONVO_PREROLL_RING_MS);
    expect("lead-in covers the late VAD flag", CONVO_PREROLL_LEAD_MS >= VAD_LATE_MS + 100);
    expect("stale cutoff is past MultiNet's end wait", CONVO_PREROLL_STALE_MS >= 1000);
    expect("gap keeps a comma, splits a real pause", CONVO_PREROLL_GAP_MS >= 400 && CONVO_PREROLL_GAP_MS <= 1000);
    /* Burst drain: 12 frames per ~20 ms pass sends 3 s in well under 1 s. */
    {
        size_t frames = ms(CONVO_PREROLL_TOTAL_MAX_MS) * 2 / 640;
        size_t passes = (frames + CONVO_UPLINK_BURST_FRAMES - 2) / (CONVO_UPLINK_BURST_FRAMES - 1);
        expect("longest pre-roll drains in under 50 passes", passes < 50);
    }
    /* Edge cases. */
    expect("null tracker gives the minimum", preroll_onset_want(NULL, 10, 5, 100, 50) == 10);
    {
        preroll_onset_t o;
        preroll_onset_init(&o);
        preroll_onset_feed(&o, 100, true, 50);
        expect("max below min is clamped up", preroll_onset_want(&o, 300, 0, 200, 1000) == 300);
        preroll_onset_feed(&o, 40, false, 50);
        expect("span capped, quiet after kept", preroll_onset_want(&o, 10, 0, 60, 1000) == 100);
        preroll_onset_feed(&o, 0, false, 50);
        expect("empty feed is ignored", o.total == 140);
    }

    if (g_failed) {
        fprintf(stderr, "%d one-breath checks failed\n", g_failed);
        return 1;
    }
    printf("one-breath checks passed\n");
    return 0;
}
