#include "push_policy.h"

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

static void test_quiet_hours(void)
{
    push_quiet_t q;
    push_quiet_default(&q);
    expect("default is on, 22:00 to 07:00", q.on && q.start_min == 22 * 60 && q.end_min == 7 * 60);
    expect("23:30 is quiet", push_quiet_now(&q, true, 23 * 60 + 30));
    expect("03:00 is quiet", push_quiet_now(&q, true, 3 * 60));
    expect("22:00 is quiet", push_quiet_now(&q, true, 22 * 60));
    expect("07:00 is not quiet", !push_quiet_now(&q, true, 7 * 60));
    expect("noon is not quiet", !push_quiet_now(&q, true, 12 * 60));
    expect("unknown clock is not quiet", !push_quiet_now(&q, false, 23 * 60));
    q.on = false;
    expect("off is never quiet", !push_quiet_now(&q, true, 23 * 60));
    q.on = true;
    q.start_min = 13 * 60;
    q.end_min = 14 * 60;
    expect("a daytime window", push_quiet_now(&q, true, 13 * 60 + 30) && !push_quiet_now(&q, true, 14 * 60));
    q.end_min = q.start_min;
    expect("an empty window is never quiet", !push_quiet_now(&q, true, 13 * 60));
    q.start_min = 1440;
    expect("a bad window is never quiet", !push_quiet_valid(&q) && !push_quiet_now(&q, true, 0));
}

static void test_hhmm(void)
{
    int m = -1;
    expect("22:00", push_hhmm_parse("22:00", &m) && m == 1320);
    expect("7:05", push_hhmm_parse("7:05", &m) && m == 425);
    expect("00:00", push_hhmm_parse("00:00", &m) && m == 0);
    expect("24:00 refused", !push_hhmm_parse("24:00", &m));
    expect("12:60 refused", !push_hhmm_parse("12:60", &m));
    expect("words refused", !push_hhmm_parse("ten", &m) && !push_hhmm_parse("", &m) && !push_hhmm_parse(NULL, &m));
    expect("seconds refused", !push_hhmm_parse("12:00:00", &m));
    char out[8];
    expect("format", push_hhmm_format(425, out, sizeof(out)) == 5 && strcmp(out, "07:05") == 0);
    expect("format refuses out of range", push_hhmm_format(1440, out, sizeof(out)) < 0);
}

static void test_ttl(void)
{
    expect("default ttl", push_ttl_s(0) == PUSH_TTL_DEFAULT_S);
    expect("short ttl raised", push_ttl_s(5) == PUSH_TTL_MIN_S);
    expect("long ttl capped", push_ttl_s(99999) == PUSH_TTL_MAX_S);
    expect("ttl kept", push_ttl_s(120) == 120);
}

static void test_admit(void)
{
    static push_queue_t pq;
    push_queue_init(&pq);
    expect("quiet hours refuse a normal push", push_admit(&pq, "GROKY_SAY: hi", false, true, 0, 0) == PUSH_ADMIT_QUIET);
    expect("quiet hours take an urgent push", push_admit(&pq, "GROKY_SAY: hi", true, true, 0, 0) == PUSH_ADMIT_OK);
    expect("empty refused", push_admit(&pq, "", false, false, 0, 0) == PUSH_ADMIT_BAD);
    char big[PUSH_TEXT_MAX + 1];
    memset(big, 'a', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    expect("too long refused", push_admit(&pq, big, false, false, 0, 0) == PUSH_ADMIT_BAD);
    for (int i = 1; i < PUSH_SLOTS; i++) {
        expect("room for more", push_admit(&pq, "GROKY_SAY: x", false, false, 0, i) == PUSH_ADMIT_OK);
    }
    expect("full queue refuses", push_admit(&pq, "GROKY_SAY: y", false, false, 0, 9) == PUSH_ADMIT_FULL);
    expect("pending count", push_pending(&pq) == PUSH_SLOTS);
    expect("admit names", strcmp(push_admit_name(PUSH_ADMIT_QUIET), "quiet_hours") == 0 &&
                              strcmp(push_admit_name(PUSH_ADMIT_FULL), "queue_full") == 0);
}

static void test_waits_for_conversation(void)
{
    static push_queue_t pq;
    push_queue_init(&pq);
    char out[PUSH_TEXT_MAX];
    int64_t t = 100000;
    (void)push_admit(&pq, "GROKY_SAY: stretch", false, false, 0, t);
    push_in_t busy = {.conversation = true};
    push_in_t clear = {0};
    expect("nothing over a conversation", push_step(&pq, &busy, t + 10, out, sizeof(out)) == PUSH_ACT_NONE);
    expect("still nothing right after it ends", push_step(&pq, &clear, t + 1000, out, sizeof(out)) == PUSH_ACT_NONE);
    expect("chime once clear for the idle gap",
           push_step(&pq, &clear, t + 10 + PUSH_IDLE_GAP_MS, out, sizeof(out)) == PUSH_ACT_CHIME);
    int64_t chimed = t + 10 + PUSH_IDLE_GAP_MS;
    expect("no words right on the chime", push_step(&pq, &clear, chimed + 100, out, sizeof(out)) == PUSH_ACT_NONE);
    expect("then the line", push_step(&pq, &clear, chimed + PUSH_CHIME_LEAD_MS, out, sizeof(out)) == PUSH_ACT_SPEAK &&
                                strcmp(out, "GROKY_SAY: stretch") == 0);
    expect("queue empty after speaking", push_pending(&pq) == 0 &&
                                             push_step(&pq, &clear, chimed + 5000, out, sizeof(out)) == PUSH_ACT_NONE);
}

static void test_conversation_during_chime(void)
{
    static push_queue_t pq;
    push_queue_init(&pq);
    char out[PUSH_TEXT_MAX];
    push_in_t busy = {.conversation = true};
    push_in_t clear = {0};
    (void)push_admit(&pq, "GROKY_SAY: one", false, false, 0, 10000);
    expect("chime", push_step(&pq, &clear, 20000, out, sizeof(out)) == PUSH_ACT_CHIME);
    expect("the person starts talking: no line", push_step(&pq, &busy, 20000 + PUSH_CHIME_LEAD_MS, out, sizeof(out)) ==
                                                     PUSH_ACT_NONE);
    expect("still pending", push_pending(&pq) == 1);
    expect("chimes again later", push_step(&pq, &clear, 20000 + PUSH_CHIME_LEAD_MS + PUSH_IDLE_GAP_MS, out,
                                           sizeof(out)) == PUSH_ACT_CHIME);
}

static void test_order_and_stale(void)
{
    static push_queue_t pq;
    push_queue_init(&pq);
    char out[PUSH_TEXT_MAX];
    push_in_t clear = {0};
    push_in_t busy = {.conversation = true};
    (void)push_admit(&pq, "GROKY_SAY: first", false, false, 60, 10000);
    (void)push_admit(&pq, "GROKY_SAY: second", false, false, 0, 11000);
    expect("held while busy", push_step(&pq, &busy, 30000, out, sizeof(out)) == PUSH_ACT_NONE);
    expect("the first expires after its ttl", push_step(&pq, &busy, 10000 + 60000, out, sizeof(out)) ==
                                                  PUSH_ACT_DROP_STALE && push_pending(&pq) == 1);
    expect("the second goes next", push_step(&pq, &clear, 80000, out, sizeof(out)) == PUSH_ACT_CHIME);
    expect("second line", push_step(&pq, &clear, 80000 + PUSH_CHIME_LEAD_MS, out, sizeof(out)) == PUSH_ACT_SPEAK &&
                              strcmp(out, "GROKY_SAY: second") == 0);
}

static void test_quiet_while_waiting(void)
{
    static push_queue_t pq;
    push_queue_init(&pq);
    char out[PUSH_TEXT_MAX];
    push_in_t quiet = {.quiet = true};
    (void)push_admit(&pq, "GROKY_SAY: late", false, false, 0, 10000);
    (void)push_admit(&pq, "GROKY_SAY: urgent", true, false, 0, 11000);
    expect("quiet hours began while it waited: dropped",
           push_step(&pq, &quiet, 20000, out, sizeof(out)) == PUSH_ACT_DROP_QUIET);
    expect("an urgent push still chimes in quiet hours", push_step(&pq, &quiet, 21000, out, sizeof(out)) ==
                                                             PUSH_ACT_CHIME);
    expect("and is spoken", push_step(&pq, &quiet, 21000 + PUSH_CHIME_LEAD_MS, out, sizeof(out)) == PUSH_ACT_SPEAK &&
                                strcmp(out, "GROKY_SAY: urgent") == 0);
}

static void test_quiet_edit(void)
{
    push_quiet_t cur;
    push_quiet_default(&cur);
    push_quiet_t out = {false, -1, -1};
    push_quiet_edit_t none = {0};
    expect("no quiet fields is no edit", !push_quiet_edit_any(&none) && !push_quiet_edit_any(NULL));
    push_quiet_edit_t off = {.has_on = true, .on = false};
    expect("turning quiet hours off keeps the window",
           push_quiet_edit_any(&off) && push_quiet_edit(&cur, &off, &out) && !out.on && out.start_min == 22 * 60 &&
               out.end_min == 7 * 60);
    push_quiet_edit_t start = {.has_start = true, .start_min = 21 * 60 + 30};
    expect("a new start keeps the end and the switch",
           push_quiet_edit(&cur, &start, &out) && out.on && out.start_min == 21 * 60 + 30 && out.end_min == 7 * 60);
    push_quiet_edit_t both = {.has_on = true, .on = true, .has_start = true, .start_min = 13 * 60, .has_end = true,
                              .end_min = 14 * 60};
    expect("all three at once", push_quiet_edit(&cur, &both, &out) && out.on && out.start_min == 13 * 60 &&
                                    out.end_min == 14 * 60);
    push_quiet_t kept = out;
    push_quiet_edit_t same = {.has_end = true, .end_min = 22 * 60};
    expect("an empty window that is on is refused and nothing changes",
           !push_quiet_edit(&cur, &same, &out) && out.start_min == kept.start_min && out.end_min == kept.end_min);
    push_quiet_edit_t same_off = {.has_on = true, .on = false, .has_end = true, .end_min = 22 * 60};
    expect("an empty window that is off is taken", push_quiet_edit(&cur, &same_off, &out) && !out.on);
    push_quiet_edit_t bad = {.has_start = true, .start_min = 1440};
    expect("an out of range time is refused", !push_quiet_edit(&cur, &bad, &out));
    expect("NULL refused", !push_quiet_edit(NULL, &off, &out) && !push_quiet_edit(&cur, NULL, &out) &&
                               !push_quiet_edit(&cur, &off, NULL));
}

static void test_take_and_put_back(void)
{
    static push_queue_t pq;
    push_queue_init(&pq);
    static push_item_t taken;
    push_in_t clear = {0};
    (void)push_admit(&pq, "GROKY_SAY: first", true, false, 60, 10000);
    (void)push_admit(&pq, "GROKY_SAY: second", false, false, 0, 11000);
    expect("take: chime", push_step_take(&pq, &clear, 20000, &taken) == PUSH_ACT_CHIME && !taken.used);
    expect("take: the line", push_step_take(&pq, &clear, 20000 + PUSH_CHIME_LEAD_MS, &taken) == PUSH_ACT_SPEAK &&
                                 taken.used && strcmp(taken.text, "GROKY_SAY: first") == 0 && push_pending(&pq) == 1);
    int64_t back_at = 20000 + PUSH_CHIME_LEAD_MS;
    expect("put back while the answer is awaited", push_put_back(&pq, &taken, back_at) && push_pending(&pq) == 2);
    expect("the idle gap starts again", push_step_take(&pq, &clear, back_at + 100, &taken) == PUSH_ACT_NONE);
    expect("it stays first and keeps its urgency and ttl",
           push_step_take(&pq, &clear, back_at + PUSH_IDLE_GAP_MS, &taken) == PUSH_ACT_CHIME);
    expect("and is spoken again", push_step_take(&pq, &clear, back_at + PUSH_IDLE_GAP_MS + PUSH_CHIME_LEAD_MS, &taken) ==
                                      PUSH_ACT_SPEAK && taken.urgent && taken.expires_ms == 10000 + 60000 &&
                                      strcmp(taken.text, "GROKY_SAY: first") == 0);
    push_item_t empty = {0};
    expect("an empty item is not put back", !push_put_back(&pq, &empty, 0) && !push_put_back(NULL, &taken, 0));
    for (int i = 0; i < PUSH_SLOTS; i++) {
        (void)push_admit(&pq, "GROKY_SAY: x", false, false, 0, 30000 + i);
    }
    expect("no room, not put back", !push_put_back(&pq, &taken, 40000));
    expect("take refuses NULL", push_step_take(&pq, &clear, 0, NULL) == PUSH_ACT_NONE);
}

int main(void)
{
    test_quiet_hours();
    test_hhmm();
    test_ttl();
    test_admit();
    test_waits_for_conversation();
    test_conversation_during_chime();
    test_order_and_stale();
    test_quiet_while_waiting();
    test_quiet_edit();
    test_take_and_put_back();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("all push_policy tests passed\n");
    return 0;
}
