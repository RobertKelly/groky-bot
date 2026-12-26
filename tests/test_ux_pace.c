/* Wake pop curve, deadline pacing and the non-blocking state
 * mailbox. gcc -Wall -Werror -I main tests/test_ux_pace.c main/ux_pace.c */
#include "ux_pace.h"

#include <stdio.h>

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

static void test_pop(void)
{
    expect("pop starts at 1.0", ux_pop_scale(0, false) == UX_SCALE_ONE);
    expect("pop peaks at 1.06 near 60 ms", ux_pop_scale(UX_POP_PEAK_MS, false) == UX_POP_PEAK_SCALE);
    expect("1.06 is 271/256", UX_POP_PEAK_SCALE * 1000 / UX_SCALE_ONE == 1058);
    expect("pop is back to 1.0 at 160 ms", ux_pop_scale(UX_POP_MS, false) == UX_SCALE_ONE);
    expect("pop stays 1.0 after it ends", ux_pop_scale(500, false) == UX_SCALE_ONE);
    expect("negative time is 1.0", ux_pop_scale(-5, false) == UX_SCALE_ONE);
    expect("pop lasts 160 ms", UX_POP_MS == 160);
    expect("pose changes inside the 100 ms wake budget", UX_POP_PEAK_MS < UX_WAKE_BUDGET_MS);
    expect("pop is visible within one 33 ms frame", ux_pop_scale(UX_FRAME_MS, false) > UX_SCALE_ONE + 2);
    int prev = UX_SCALE_ONE;
    int rising = 1;
    for (int t = 1; t <= UX_POP_PEAK_MS; t++) {
        int s = ux_pop_scale(t, false);
        if (s < prev) {
            rising = 0;
        }
        prev = s;
    }
    expect("pop rises monotonically to the peak", rising);
    int falling = 1;
    prev = UX_POP_PEAK_SCALE;
    for (int t = UX_POP_PEAK_MS; t <= UX_POP_MS; t++) {
        int s = ux_pop_scale(t, false);
        if (s > prev) {
            falling = 0;
        }
        prev = s;
    }
    expect("pop settles monotonically to 1.0", falling);
    int never_over = 1;
    int never_under = 1;
    for (int t = -10; t < 400; t++) {
        int s = ux_pop_scale(t, false);
        if (s > UX_POP_PEAK_SCALE) {
            never_over = 0;
        }
        if (s < UX_SCALE_ONE) {
            never_under = 0;
        }
    }
    expect("pop never exceeds 1.06", never_over);
    expect("pop never shrinks below 1.0", never_under);
    expect("reduced motion has no overshoot", ux_pop_scale(UX_POP_PEAK_MS, true) == UX_SCALE_ONE);
    expect("reduced motion pop is done at once", ux_pop_done(0, true));
    expect("pop not done mid way", !ux_pop_done(80, false));
    expect("pop done at 160 ms", ux_pop_done(160, false));
}

static void test_lead(void)
{
    ux_pace_t p;
    ux_pace_init(&p);
    expect("no lead before any decode", ux_pace_lead(&p) == 0);
    ux_pace_note_decode(&p, 12000);
    expect("first sample seeds the average", p.ewma_us == 12000);
    expect("no lead when a decode fits a frame", ux_pace_lead(&p) == 0);
    ux_pace_init(&p);
    ux_pace_note_decode(&p, 80000);
    expect("80 ms decode asks 3 frames ahead", ux_pace_lead(&p) == 3);
    ux_pace_init(&p);
    ux_pace_note_decode(&p, 50000);
    expect("50 ms decode asks 2 frames ahead", ux_pace_lead(&p) == 2);
    ux_pace_init(&p);
    ux_pace_note_decode(&p, 109000);
    expect("109 ms decode is capped at the max lead", ux_pace_lead(&p) == UX_PACE_MAX_LEAD);
    ux_pace_init(&p);
    ux_pace_note_decode(&p, 15000);
    ux_pace_note_decode(&p, 100000);
    expect("one slow frame moves the average a quarter", p.ewma_us == 15000 + (100000 - 15000) / 4);
    for (int i = 0; i < 40; i++) {
        ux_pace_note_decode(&p, 15000);
    }
    expect("lead returns to 0 once decodes are fast again", ux_pace_lead(&p) == 0);
    ux_pace_note_decode(&p, -1);
    expect("a negative sample is ignored", ux_pace_lead(&p) == 0);
}

static void test_pick(void)
{
    int seqs[4] = {5, 5, 5, 7};
    int frames[4] = {10, 12, 16, 11};
    expect("exact frame wins", ux_pace_pick(seqs, frames, 4, 5, 12) == 1);
    expect("ahead frame preferred over behind", ux_pace_pick(seqs, frames, 4, 5, 11) == 1);
    expect("earliest ahead frame", ux_pace_pick(seqs, frames, 4, 5, 9) == 0);
    expect("ahead within 3 frames is used", ux_pace_pick(seqs, frames, 4, 5, 13) == 2);
    expect("newest behind frame when nothing ahead", ux_pace_pick(seqs, frames, 4, 5, 19) == 2);
    expect("other clip never chosen", ux_pace_pick(seqs, frames, 4, 7, 20) == -1);
    expect("too far behind is not shown", ux_pace_pick(seqs, frames, 4, 5, 30) == -1);
    expect("too far ahead is not shown", ux_pace_pick(seqs, frames, 4, 5, 2) == -1);
    int empty_seq[2] = {-1, -1};
    int empty_frame[2] = {-1, -1};
    expect("empty cache picks nothing", ux_pace_pick(empty_seq, empty_frame, 2, 5, 3) == -1);
    expect("NULL cache picks nothing", ux_pace_pick(NULL, NULL, 0, 5, 3) == -1);
}

/* Simulate the decoder at 100 ms a frame against a 30 fps clock, as in
 * the "inflate 109 ms" log. With the lead the face never freezes on one
 * frame for long, and the clip keeps wall time. */
static void test_deadline_sim(int use_lead, int *max_hold_ms, int *presented, int *lag_x10)
{
    ux_pace_t p;
    ux_pace_init(&p);
    int slot_seq[4] = {-1, -1, -1, -1};
    int slot_frame[4] = {-1, -1, -1, -1};
    int next_slot = 0;
    int decoding = -1;
    int decode_left = 0;
    int last_present_ms = 0;
    int last_frame = -1;
    long lag_sum = 0;
    *max_hold_ms = 0;
    *presented = 0;
    for (int ms = 0; ms < 3000; ms++) {
        int target = ms / 33;
        if (decoding < 0) {
            int lead = use_lead ? ux_pace_lead(&p) : 0;
            decoding = target + lead;
            decode_left = 100;
        }
        if (--decode_left <= 0) {
            slot_seq[next_slot] = 1;
            slot_frame[next_slot] = decoding;
            next_slot = (next_slot + 1) % 4;
            ux_pace_note_decode(&p, 100000);
            decoding = -1;
        }
        if (ms % 33 == 0) {
            int slot = ux_pace_pick(slot_seq, slot_frame, 4, 1, target);
            if (slot >= 0 && slot_frame[slot] != last_frame) {
                int hold = ms - last_present_ms;
                if (hold > *max_hold_ms && last_frame >= 0) {
                    *max_hold_ms = hold;
                }
                last_present_ms = ms;
                last_frame = slot_frame[slot];
                lag_sum += target > last_frame ? target - last_frame : last_frame - target;
                (*presented)++;
            }
        }
    }
    *lag_x10 = *presented > 0 ? (int)(lag_sum * 10 / *presented) : 999;
}

static void test_deadline(void)
{
    int hold_lead = 0;
    int shown_lead = 0;
    int hold_plain = 0;
    int shown_plain = 0;
    int lag_lead = 0;
    int lag_plain = 0;
    test_deadline_sim(1, &hold_lead, &shown_lead, &lag_lead);
    test_deadline_sim(0, &hold_plain, &shown_plain, &lag_plain);
    printf("   lead: max hold %d ms, %d new frames, lag %d.%d frames; "
           "no lead: max hold %d ms, %d new frames, lag %d.%d frames\n",
           hold_lead, shown_lead, lag_lead / 10, lag_lead % 10, hold_plain, shown_plain,
           lag_plain / 10, lag_plain % 10);
    expect("slow decode never freezes the face for more than 200 ms", hold_lead <= 200);
    expect("slow decode still shows a new frame at least 5 times a second", shown_lead >= 5 * 3);
    expect("with the lead the shown frame is within one frame of the clock", lag_lead <= 10);
    expect("the lead cuts the lag of chasing the due frame", lag_lead < lag_plain);
    expect("lead shows at least as many fresh frames as chasing the due frame", shown_lead >= shown_plain);
}

static void test_mailbox(void)
{
    ux_mailbox_t mb;
    int v = -1;
    ux_mailbox_init(&mb, 0);
    expect("empty mailbox has nothing", !ux_mailbox_take(&mb, &v));
    ux_mailbox_post(&mb, 1);
    expect("posted value is taken", ux_mailbox_take(&mb, &v) && v == 1);
    expect("a value is taken once", !ux_mailbox_take(&mb, &v));
    ux_mailbox_post(&mb, 1);
    ux_mailbox_post(&mb, 3);
    ux_mailbox_post(&mb, 0);
    expect("latest value wins", ux_mailbox_take(&mb, &v) && v == 0);
    expect("then empty again", !ux_mailbox_take(&mb, &v));
    ux_mailbox_post(&mb, 2);
    expect("take with NULL still clears", ux_mailbox_take(&mb, NULL));
    expect("cleared", !ux_mailbox_take(&mb, &v));
    /* post() must never wait: 1e6 posts with no reader finish. */
    for (int i = 0; i < 1000000; i++) {
        ux_mailbox_post(&mb, i & 3);
    }
    expect("a million posts without a reader do not block", ux_mailbox_take(&mb, &v) && v == (999999 & 3));
}

int main(void)
{
    test_pop();
    test_lead();
    test_pick();
    test_deadline();
    test_mailbox();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("ux_pace ok\n");
    return 0;
}
