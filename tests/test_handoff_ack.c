#include "handoff_ack.h"
#include "voice_persona.h"

#include <stdio.h>
#include <string.h>

static int g_fail;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_fail++;
    } else {
        printf("ok %s\n", name);
    }
}

static void test_ack_lines(void)
{
    char out[HANDOFF_ACK_MAX];

    expect("short request is restated",
           handoff_ack_line(NULL, "your latest pull request", out, sizeof(out)) > 0 &&
               strcmp(out, "Checking on your latest pull request.") == 0);
    expect("calendar request is restated",
           handoff_ack_line(NULL, "the calendar for tomorrow", out, sizeof(out)) > 0 &&
               strcmp(out, "Checking on the calendar for tomorrow.") == 0);
    expect("heard question is restated without the question stem",
           handoff_ack_line("What's my latest pull request?", "", out, sizeof(out)) > 0 &&
               strcmp(out, "Checking on my latest pull request.") == 0);
    expect("trailing question mark is dropped",
           handoff_ack_line(NULL, "the latest pull request?", out, sizeof(out)) > 0 &&
               strcmp(out, "Checking on the latest pull request.") == 0);
    expect("long request falls back to a short line",
           handoff_ack_line(NULL,
                            "please look through every message from the last three weeks and tell me what I missed",
                            out, sizeof(out)) > 0 &&
               strcmp(out, "Checking on that.") == 0);
    expect("empty inputs fall back",
           handoff_ack_line("", "", out, sizeof(out)) > 0 && strcmp(out, "Checking on that.") == 0);
    expect("backend names are not spoken back",
           handoff_ack_line(NULL, "ask Grok Bot about lunch", out, sizeof(out)) > 0 &&
               strcmp(out, "Checking on that.") == 0);
    expect("specific restatement stays first person",
           handoff_ack_line(NULL, "your latest pull request", out, sizeof(out)) > 0 &&
               voice_persona_spoken_ok(out));
    expect("fallback stays first person", voice_persona_spoken_ok("Checking on that."));
    expect("let me check stays first person", voice_persona_spoken_ok("Let me check."));
    expect("tiny buffer fails", handoff_ack_line(NULL, "calendar", out, 4) < 0);
}

static void test_timing_policy(void)
{
    expect("dispatch never waits for the acknowledgement", !handoff_ack_blocks_dispatch());
    expect("firmware speaks when nothing is playing", handoff_ack_should_speak(false, false));
    expect("firmware skips a second ack while audio is already playing", !handoff_ack_should_speak(true, false));
    expect("firmware speaks only once per handoff", !handoff_ack_should_speak(false, true));
    expect("queued ack holds the callback", handoff_ack_holds_answer(true, false, false));
    expect("started ack holds the callback", handoff_ack_holds_answer(false, true, false));
    expect("playing ack holds the callback", handoff_ack_holds_answer(false, false, true));
    expect("idle ack does not hold the callback", !handoff_ack_holds_answer(false, false, false));
    expect("tool-call done does not clear an unstarted ack", !handoff_ack_clears_on_done(false));
    expect("ack done clears after the ack started", handoff_ack_clears_on_done(true));
}

int main(void)
{
    test_ack_lines();
    test_timing_policy();
    if (g_fail) {
        fprintf(stderr, "%d failed\n", g_fail);
        return 1;
    }
    printf("all handoff_ack tests passed\n");
    return 0;
}
