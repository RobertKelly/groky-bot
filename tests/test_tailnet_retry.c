#include "tailnet_retry.h"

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

int main(void)
{
    tailnet_retry_t r;
    char why[48];
    tailnet_retry_init(&r);
    expect("first retry is due immediately", tailnet_retry_due(&r, 0) && tailnet_retry_can_attempt(&r));
    expect("null retry is never due", !tailnet_retry_due(NULL, 0) && !tailnet_retry_can_attempt(NULL));
    expect("delay starts at the minimum", tailnet_retry_delay_ms(0) == TAILNET_RETRY_MIN_MS &&
                                             tailnet_retry_delay_ms(1) == TAILNET_RETRY_MIN_MS);
    expect("delay doubles", tailnet_retry_delay_ms(2) == 4000 && tailnet_retry_delay_ms(3) == 8000 &&
                                tailnet_retry_delay_ms(4) == 16000);
    expect("delay caps at the maximum", tailnet_retry_delay_ms(5) == TAILNET_RETRY_MAX_MS &&
                                           tailnet_retry_delay_ms(20) == TAILNET_RETRY_MAX_MS);

    tailnet_retry_note_attempt(&r, 1000);
    expect("after the first attempt the next try waits the minimum",
           r.attempts == 1 && r.next_ms == 1000 + TAILNET_RETRY_MIN_MS && !tailnet_retry_due(&r, 2999) &&
               tailnet_retry_due(&r, 3000));
    tailnet_retry_note_fail(&r);
    expect("one failure does not give up", !r.gave_up && tailnet_retry_can_attempt(&r));
    tailnet_retry_note_attempt(&r, 3000);
    expect("the second attempt backs off further", r.attempts == 2 && r.next_ms == 7000);
    tailnet_retry_note_up(&r);
    expect("coming up resets the retry clock", r.attempts == 0 && !r.gave_up && tailnet_retry_due(&r, 0));

    for (int i = 0; i < TAILNET_RETRY_MAX_ATTEMPTS; i++) {
        tailnet_retry_note_attempt(&r, 1000 * (i + 1));
        tailnet_retry_note_fail(&r);
    }
    expect("five failed starts give up", r.attempts == TAILNET_RETRY_MAX_ATTEMPTS && r.gave_up);
    expect("gave up stops further attempts", !tailnet_retry_can_attempt(&r) && !tailnet_retry_due(&r, 100000));
    tailnet_retry_note_attempt(&r, 200000);
    expect("a sixth attempt is ignored after give up", r.attempts == TAILNET_RETRY_MAX_ATTEMPTS && r.gave_up);
    tailnet_retry_reset(&r);
    expect("a reset allows another five attempts", r.attempts == 0 && !r.gave_up && tailnet_retry_can_attempt(&r));

    expect("start again when the tailnet is off and wifi is up",
           tailnet_retry_should_start(TAILNET_OFF, true, false, false, false));
    expect("start again after an error with no client running",
           tailnet_retry_should_start(TAILNET_ERROR, true, false, false, false));
    expect("do not start without wifi", !tailnet_retry_should_start(TAILNET_OFF, false, false, false, false));
    expect("do not start while a start is already running",
           !tailnet_retry_should_start(TAILNET_OFF, true, true, false, false));
    expect("do not tear down a live client that is reconnecting",
           !tailnet_retry_should_start(TAILNET_RECONNECTING, true, false, true, false));
    expect("do not restart a client that is waiting for login",
           !tailnet_retry_should_start(TAILNET_NEEDS_LOGIN, true, false, true, false));
    expect("do not restart a connected client",
           !tailnet_retry_should_start(TAILNET_CONNECTED, true, false, true, false));
    expect("a live client in the error phase is left to its own retries",
           !tailnet_retry_should_start(TAILNET_ERROR, true, false, true, false));
    expect("gave up does not start again on its own",
           !tailnet_retry_should_start(TAILNET_OFF, true, false, false, true));

    expect("connected wins over gave up", tailnet_link_of(true, true) == TAILNET_LINK_CONNECTED);
    expect("gave up is reported when not connected", tailnet_link_of(false, true) == TAILNET_LINK_GAVE_UP);
    expect("otherwise the link is connecting", tailnet_link_of(false, false) == TAILNET_LINK_CONNECTING);
    expect("link names match the health values",
           strcmp(tailnet_link_name(TAILNET_LINK_CONNECTED), "connected") == 0 &&
               strcmp(tailnet_link_name(TAILNET_LINK_CONNECTING), "connecting") == 0 &&
               strcmp(tailnet_link_name(TAILNET_LINK_GAVE_UP), "gave_up") == 0);
    expect("give up reason names the attempt count",
           tailnet_gave_up_reason(5, why, sizeof(why)) > 0 && strcmp(why, "tailnet gave up after 5 attempts") == 0);
    expect("a short give up buffer is refused", tailnet_gave_up_reason(5, why, 8) < 0);

    expect("the first stage log is due", tailnet_retry_stage_log_due(0, 1000));
    expect("stage logs wait the quiet interval",
           !tailnet_retry_stage_log_due(1000, 1000 + TAILNET_STAGE_LOG_MS - 1) &&
               tailnet_retry_stage_log_due(1000, 1000 + TAILNET_STAGE_LOG_MS));

    if (g_failed) {
        fprintf(stderr, "%d tailnet retry checks failed\n", g_failed);
        return 1;
    }
    printf("tailnet retry checks passed\n");
    return 0;
}
