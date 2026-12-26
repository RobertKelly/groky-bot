#include "handoff_pace.h"
#include "local_bots.h"
#include "local_mode.h"
#include "still_working.h"
#include "voice_persona.h"
#include "voice_turn.h"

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

static int has(const char *s, const char *needle)
{
    return s != NULL && needle != NULL && strstr(s, needle) != NULL;
}

static void test_spoken_lines(void)
{
    char ack[320];
    char line[128];
    const char *out;

    expect("ack builds", local_mode_ask_ack("call_1", 202, ack, sizeof(ack)) > 0);
    expect("ack is pending", voice_turn_ask_accepted(202, ack));
    expect("ack stays silent after the tool", !voice_turn_tool_wants_reply("ask_grok_bot", true));
    out = strstr(ack, "\"function_call_output\":\"");
    expect("ack carries the spoken contract", out != NULL);
    if (out != NULL) {
        out += strlen("\"function_call_output\":\"");
        expect("ack text is first person", strncmp(out, VOICE_PERSONA_ASK_ACK, strlen(VOICE_PERSONA_ASK_ACK)) == 0);
        expect("ack does not name a backend", voice_persona_spoken_ok(VOICE_PERSONA_ASK_ACK));
    }

    expect("ask failure is first person", voice_persona_spoken_ok(VOICE_PERSONA_ASK_FAILED));
    expect("ask failure does not mention Grok Bot", !has(VOICE_PERSONA_ASK_FAILED, "Grok Bot"));
    expect("follow-up failure is tagged", strncmp(VOICE_PERSONA_FOLLOWUP_FAILED, "GROKY_SAY:", 10) == 0);
    expect("follow-up failure is first person", voice_persona_spoken_ok(VOICE_PERSONA_FOLLOWUP_FAILED));

    expect("empty failed callback speaks",
           local_mode_callback_line("", "error", line, sizeof(line)) &&
               strcmp(line, VOICE_PERSONA_CALLBACK_FAILED) == 0);
    expect("callback failure is first person", voice_persona_spoken_ok(line));
    expect("ok callback keeps the answer",
           local_mode_callback_line("It is sunny.", "ok", line, sizeof(line)) &&
               strcmp(line, "GROKY_SAY: It is sunny.") == 0);

    expect("first wait line is first person", voice_persona_spoken_ok(STILL_WORKING_FIRST_LINE));
    expect("second wait line is first person", voice_persona_spoken_ok(STILL_WORKING_SECOND_LINE));
    expect("wait lines stay short", strlen(STILL_WORKING_FIRST_LINE) < 40 && strlen(STILL_WORKING_SECOND_LINE) < 40);
}

static void test_session_contract(void)
{
    expect("ask failure stays first person", voice_persona_spoken_ok(VOICE_PERSONA_ASK_FAILED));
    expect("callback failure stays first person", voice_persona_spoken_ok(VOICE_PERSONA_CALLBACK_FAILED));
    expect("follow-up failure stays first person", voice_persona_spoken_ok(VOICE_PERSONA_FOLLOWUP_FAILED));
    expect("named-bot description stays first person", voice_persona_spoken_ok(LOCAL_ASK_BOT_TOOL.description));
    expect("list-bots description stays first person", voice_persona_spoken_ok(LOCAL_LIST_BOTS_TOOL.description));
    expect("default-bot description stays first person", voice_persona_spoken_ok(LOCAL_SET_DEFAULT_BOT_TOOL.description));
    expect("remind description stays first person", voice_persona_spoken_ok(LOCAL_REMIND_ME_TOOL.description));
    expect("bots rule stays first person", voice_persona_spoken_ok(LOCAL_BOTS_RULE));
    expect("notes rule stays first person", voice_persona_spoken_ok(LOCAL_GROKBOT_NOTES_RULE));
}

static void test_pace(void)
{
    still_working_t sw;
    still_working_in_t in = {
        .awaiting = true,
        .session_ready = true,
    };
    int64_t ask = 5000000;

    expect("first update is sooner than 20 s", STILL_WORKING_FIRST_MS == HANDOFF_STILL_FIRST_MS);
    expect("second update is sooner than 45 s", STILL_WORKING_SECOND_MS == HANDOFF_STILL_SECOND_MS);
    expect("first update is inside 10 s", STILL_WORKING_FIRST_MS <= 10000);
    expect("second update is inside 25 s", STILL_WORKING_SECOND_MS <= 25000);
    expect("wait timeout stays 60 s", HANDOFF_WAIT_MS == 60000);
    expect("updates finish before the wait ends",
           STILL_WORKING_SECOND_MS + STILL_WORKING_GRACE_MS < HANDOFF_WAIT_MS);

    still_working_init(&sw);
    still_working_arm(&sw, ask);
    expect("no update before the first slot", still_working_due(&sw, ask + (HANDOFF_STILL_FIRST_MS - 20) * 1000LL, &in) == NULL);
    expect("first update at the first slot",
           strcmp(still_working_due(&sw, ask + HANDOFF_STILL_FIRST_MS * 1000LL, &in), STILL_WORKING_FIRST_LINE) == 0);
    expect("second update at the second slot",
           strcmp(still_working_due(&sw, ask + HANDOFF_STILL_SECOND_MS * 1000LL, &in), STILL_WORKING_SECOND_LINE) == 0);

    expect("same webhook URL reuses the open client",
           handoff_http_reuse("https://example.com/hook", "https://example.com/hook"));
    expect("a different webhook URL does not reuse",
           !handoff_http_reuse("https://example.com/hook", "https://example.com/other"));
    expect("an empty cached URL does not reuse", !handoff_http_reuse("", "https://example.com/hook"));
    expect("elapsed ms from microseconds", handoff_elapsed_ms(1000, 4500) == 3);
    expect("elapsed ms is zero when start is missing", handoff_elapsed_ms(0, 4500) == 0);
}

int main(void)
{
    test_spoken_lines();
    test_session_contract();
    test_pace();
    if (g_fail) {
        fprintf(stderr, "%d failed\n", g_fail);
        return 1;
    }
    printf("all voice_persona tests passed\n");
    return 0;
}
