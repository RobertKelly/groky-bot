/* Host tests for main/still_working.c: the spoken waiting updates while a
 * Grok Bot answer is on its way. */
#include "still_working.h"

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
#define ASK MS(5000)

static still_working_in_t clear_in(void)
{
    still_working_in_t in = {
        .awaiting = true,
        .session_ready = true,
    };
    return in;
}

static int same(const char *a, const char *b)
{
    return a != NULL && b != NULL && strcmp(a, b) == 0;
}

/* Every 20 ms from..to (ms after the ask): the lines said, in order. */
static int run(still_working_t *sw, int from, int to, const still_working_in_t *in, const char **said, int max)
{
    int n = 0;
    for (int t = from; t <= to; t += 20) {
        const char *line = still_working_due(sw, ASK + MS(t), in);
        if (line != NULL) {
            if (n < max) {
                said[n] = line;
            }
            n++;
        }
    }
    return n;
}

static void test_lines(void)
{
    expect("first line is tagged and verbatim", same(STILL_WORKING_FIRST_LINE, "GROKY_SAY: Still checking."));
    expect("second line differs from the first", strcmp(STILL_WORKING_FIRST_LINE, STILL_WORKING_SECOND_LINE) != 0);
    expect("second line is tagged", strncmp(STILL_WORKING_SECOND_LINE, "GROKY_SAY:", 10) == 0);
    expect("two updates at most", STILL_WORKING_MAX == 2);
    expect("first at 8 s, second at 22 s", STILL_WORKING_FIRST_MS == 8000 && STILL_WORKING_SECOND_MS == 22000);
    expect("both updates come before the 60 s wait ends",
           STILL_WORKING_SECOND_MS + STILL_WORKING_GRACE_MS < 60000);
    expect("the first slot's grace ends before the second slot",
           STILL_WORKING_FIRST_MS + STILL_WORKING_GRACE_MS < STILL_WORKING_SECOND_MS);
}

static void test_not_armed(void)
{
    still_working_t sw;
    still_working_init(&sw);
    still_working_in_t in = clear_in();
    const char *said[4];
    expect("no ask, no update", run(&sw, 0, 70000, &in, said, 4) == 0);
    expect("NULL state is safe", still_working_due(NULL, ASK, &in) == NULL);
    expect("NULL input is safe", still_working_due(&sw, ASK, NULL) == NULL);
}

static void test_two_updates_on_time(void)
{
    still_working_t sw;
    still_working_init(&sw);
    still_working_arm(&sw, ASK);
    still_working_in_t in = clear_in();
    const char *said[4];
    expect("nothing before 8 s", run(&sw, 0, STILL_WORKING_FIRST_MS - 20, &in, said, 4) == 0);
    expect("first update at 8 s",
           same(still_working_due(&sw, ASK + MS(STILL_WORKING_FIRST_MS), &in), STILL_WORKING_FIRST_LINE));
    expect("said once only", run(&sw, STILL_WORKING_FIRST_MS + 20, STILL_WORKING_SECOND_MS - 20, &in, said, 4) == 0);
    expect("second update at 22 s",
           same(still_working_due(&sw, ASK + MS(STILL_WORKING_SECOND_MS), &in), STILL_WORKING_SECOND_LINE));
    expect("never a third", run(&sw, STILL_WORKING_SECOND_MS + 20, 200000, &in, said, 4) == 0);
    expect("disarmed after the second", !sw.armed);
}

static void test_answer_first(void)
{
    still_working_t sw;
    still_working_in_t in = clear_in();
    const char *said[4];

    /* The answer arrives before the first slot. */
    still_working_init(&sw);
    still_working_arm(&sw, ASK);
    in.answer_in = true;
    expect("answer in before 8 s: no updates", run(&sw, 0, 70000, &in, said, 4) == 0);
    expect("answer in disarms", !sw.armed);

    /* The answer arrives between the two slots. */
    in = clear_in();
    still_working_init(&sw);
    still_working_arm(&sw, ASK);
    expect("first update said",
           run(&sw, 0, STILL_WORKING_FIRST_MS + 2000, &in, said, 4) == 1 && same(said[0], STILL_WORKING_FIRST_LINE));
    in.answer_in = true;
    expect("answer in after the first: no second",
           run(&sw, STILL_WORKING_FIRST_MS + 2020, 70000, &in, said, 4) == 0);

    /* The caller cancels when the answer is submitted. */
    in = clear_in();
    still_working_init(&sw);
    still_working_arm(&sw, ASK);
    still_working_cancel(&sw);
    expect("cancel: no updates even if still awaited", run(&sw, 0, 70000, &in, said, 4) == 0);

    /* No longer awaited: played, cancelled, or the 60 s wait ran out. */
    in = clear_in();
    still_working_init(&sw);
    still_working_arm(&sw, ASK);
    in.awaiting = false;
    expect("not awaited: no updates", run(&sw, 0, 70000, &in, said, 4) == 0);
    in.awaiting = true;
    expect("awaited again later does not revive it", run(&sw, 0, 70000, &in, said, 4) == 0);
}

static void test_busy_skips(void)
{
    const char *said[4];
    still_working_t sw;

    /* Each busy reason holds the update through the whole first slot. */
    for (int why = 0; why < 5; why++) {
        still_working_in_t in = clear_in();
        switch (why) {
        case 0: in.person_talking = true; break;
        case 1: in.reply_busy = true; break;
        case 2: in.spoken_waiting = true; break;
        case 3: in.outbound_waiting = true; break;
        default: in.session_ready = false; break;
        }
        still_working_init(&sw);
        still_working_arm(&sw, ASK);
        int n = run(&sw, 0, STILL_WORKING_FIRST_MS + STILL_WORKING_GRACE_MS, &in, said, 4);
        char name[96];
        snprintf(name, sizeof(name), "busy reason %d holds the first update", why);
        expect(name, n == 0);
        /* Clear after the grace: the first slot is skipped, not said late. */
        in = clear_in();
        n = run(&sw, STILL_WORKING_FIRST_MS + STILL_WORKING_GRACE_MS + 20, STILL_WORKING_SECOND_MS - 20, &in, said, 4);
        snprintf(name, sizeof(name), "busy reason %d: the first update is skipped, not late", why);
        expect(name, n == 0);
        n = run(&sw, STILL_WORKING_SECOND_MS, 70000, &in, said, 4);
        snprintf(name, sizeof(name), "busy reason %d: the second still comes on time", why);
        expect(name, n == 1 && same(said[0], STILL_WORKING_SECOND_LINE));
    }

    /* Busy briefly at the slot, clear within the grace: said then. */
    still_working_in_t in = clear_in();
    still_working_init(&sw);
    still_working_arm(&sw, ASK);
    in.reply_busy = true;
    expect("busy at 8 s", run(&sw, 0, STILL_WORKING_FIRST_MS + 2000, &in, said, 4) == 0);
    in.reply_busy = false;
    expect("said once clear within the grace",
           same(still_working_due(&sw, ASK + MS(STILL_WORKING_FIRST_MS + 2020), &in), STILL_WORKING_FIRST_LINE));

    /* Busy the whole time: nothing, ever. */
    in = clear_in();
    in.person_talking = true;
    still_working_init(&sw);
    still_working_arm(&sw, ASK);
    expect("busy throughout: no updates", run(&sw, 0, 70000, &in, said, 4) == 0);
    in.person_talking = false;
    expect("busy throughout: nothing said once clear later", run(&sw, 70020, 120000, &in, said, 4) == 0);
}

static void test_late_tick(void)
{
    /* voice_task was not ticking (session down) past both slots. */
    still_working_t sw;
    still_working_init(&sw);
    still_working_arm(&sw, ASK);
    still_working_in_t in = clear_in();
    expect("a tick long after both slots says nothing", still_working_due(&sw, ASK + MS(58000), &in) == NULL);
    expect("and disarms", !sw.armed);

    /* First tick lands in the second slot: only the second line. */
    still_working_init(&sw);
    still_working_arm(&sw, ASK);
    expect("first tick at 23 s says the second line",
           same(still_working_due(&sw, ASK + MS(STILL_WORKING_SECOND_MS + 1000), &in), STILL_WORKING_SECOND_LINE));
}

static void test_new_ask_resets(void)
{
    still_working_t sw;
    still_working_in_t in = clear_in();
    const char *said[4];
    still_working_init(&sw);
    still_working_arm(&sw, ASK);
    expect("first ask: first update", run(&sw, 0, STILL_WORKING_FIRST_MS + 2000, &in, said, 4) == 1);
    int64_t ask2 = ASK + MS(STILL_WORKING_SECOND_MS - 6000);
    still_working_arm(&sw, ask2);
    expect("old second slot is gone", still_working_due(&sw, ASK + MS(STILL_WORKING_SECOND_MS), &in) == NULL);
    expect("new first update 8 s after the new ask",
           same(still_working_due(&sw, ask2 + MS(STILL_WORKING_FIRST_MS), &in), STILL_WORKING_FIRST_LINE));
    expect("new second update 22 s after the new ask",
           same(still_working_due(&sw, ask2 + MS(STILL_WORKING_SECOND_MS), &in), STILL_WORKING_SECOND_LINE));
    expect("still two per ask", still_working_due(&sw, ask2 + MS(STILL_WORKING_SECOND_MS + 5000), &in) == NULL);

    /* Re-arm after a cancel (answer came, then a new ask). */
    still_working_cancel(&sw);
    still_working_arm(&sw, ASK + MS(100000));
    expect("re-armed after cancel",
           same(still_working_due(&sw, ASK + MS(100000 + STILL_WORKING_FIRST_MS), &in), STILL_WORKING_FIRST_LINE));
}

int main(void)
{
    test_lines();
    test_not_armed();
    test_two_updates_on_time();
    test_answer_first();
    test_busy_skips();
    test_late_tick();
    test_new_ask_resets();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("all still_working tests passed\n");
    return 0;
}
