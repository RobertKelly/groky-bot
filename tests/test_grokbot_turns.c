#include "grokbot_turns.h"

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

static void test_kinds(void)
{
    expect("no kind is an answer", gb_kind_parse(NULL, false) == GB_KIND_ANSWER);
    expect("empty kind is an answer", gb_kind_parse("", false) == GB_KIND_ANSWER);
    expect("answer", gb_kind_parse("answer", false) == GB_KIND_ANSWER);
    expect("final is an answer", gb_kind_parse("final", false) == GB_KIND_ANSWER);
    expect("progress", gb_kind_parse("progress", false) == GB_KIND_PROGRESS);
    expect("partial is progress", gb_kind_parse("partial", false) == GB_KIND_PROGRESS);
    expect("question", gb_kind_parse("question", false) == GB_KIND_QUESTION);
    expect("push", gb_kind_parse("push", false) == GB_KIND_PUSH);
    expect("reminder is a push", gb_kind_parse("reminder", false) == GB_KIND_PUSH);
    expect("briefing is a push", gb_kind_parse("briefing", false) == GB_KIND_PUSH);
    expect("push flag alone is a push", gb_kind_parse(NULL, true) == GB_KIND_PUSH);
    expect("push flag with kind push", gb_kind_parse("push", true) == GB_KIND_PUSH);
    expect("push flag with another kind is refused", gb_kind_parse("answer", true) == GB_KIND_BAD);
    expect("unknown kind is refused", gb_kind_parse("shout", false) == GB_KIND_BAD);
    expect("kinds are case sensitive", gb_kind_parse("Progress", false) == GB_KIND_BAD);
    expect("kind names", strcmp(gb_kind_name(GB_KIND_QUESTION), "question") == 0 &&
                             strcmp(gb_kind_name(GB_KIND_PUSH), "push") == 0);
}

static void test_rid(void)
{
    expect("call id ok", gb_rid_ok("call_abc-123"));
    expect("dotted and colon ok", gb_rid_ok("req:1.2"));
    expect("empty refused", !gb_rid_ok(""));
    expect("NULL refused", !gb_rid_ok(NULL));
    expect("space refused", !gb_rid_ok("a b"));
    expect("quote refused", !gb_rid_ok("a\"b"));
    char longest[GB_RID_MAX];
    memset(longest, 'a', sizeof(longest) - 1);
    longest[sizeof(longest) - 1] = '\0';
    char too_long[GB_RID_MAX + 1];
    memset(too_long, 'a', sizeof(too_long) - 1);
    too_long[sizeof(too_long) - 1] = '\0';
    expect("64 characters ok", gb_rid_ok(longest));
    expect("65 characters refused", !gb_rid_ok(too_long));
}

static void test_progress(void)
{
    gb_progress_t p;
    gb_progress_init(&p);
    expect("nothing awaited: ignored", gb_progress_decide(&p, false, false, MS(1)) == GB_PROGRESS_NOT_AWAITED);
    expect("answer already in: ignored", gb_progress_decide(&p, true, true, MS(1)) == GB_PROGRESS_ANSWER_IN);
    for (int i = 0; i < GB_PROGRESS_MAX; i++) {
        expect("progress spoken while awaited", gb_progress_decide(&p, true, false, MS(1)) == GB_PROGRESS_SPEAK);
    }
    expect("past the limit: ignored", gb_progress_decide(&p, true, false, MS(1)) == GB_PROGRESS_LIMIT);
    expect("a new ask resets the count", gb_progress_decide(&p, true, false, MS(2)) == GB_PROGRESS_SPEAK);
    expect("why names", strcmp(gb_progress_why(GB_PROGRESS_NOT_AWAITED), "not_awaited") == 0 &&
                            strcmp(gb_progress_why(GB_PROGRESS_LIMIT), "limit") == 0);
}

static void test_question_flow(void)
{
    gb_question_t q;
    gb_question_init(&q);
    expect("idle at start", !gb_question_active(&q));
    expect("bad id refused", gb_question_begin(&q, "a b", 0) == GB_Q_BAD_ID && !gb_question_active(&q));
    expect("question begins", gb_question_begin(&q, "call_1", MS(1000)) == GB_Q_OK && q.phase == GB_Q_ASKING);
    expect("no capture before it is spoken", !gb_question_commit(&q, MS(1500)));
    gb_question_spoken(&q, MS(3000));
    expect("listening once spoken", q.phase == GB_Q_LISTEN);
    expect("not expired inside the reply window", !gb_question_expired(&q, MS(3000 + GB_QUESTION_REPLY_MS)));
    expect("a committed turn is captured", gb_question_commit(&q, MS(5000)) && q.phase == GB_Q_CAPTURE);
    expect("a second commit is not captured", !gb_question_commit(&q, MS(5100)));
    expect("a blank transcript keeps listening", gb_question_heard(&q, " . ") == GB_HEARD_EMPTY &&
                                                    q.phase == GB_Q_LISTEN);
    expect("capture again", gb_question_commit(&q, MS(6000)));
    expect("the reply is heard", gb_question_heard(&q, "the blue one") == GB_HEARD_REPLY && !gb_question_active(&q));
    expect("a later transcript is not a reply", gb_question_heard(&q, "thanks") == GB_HEARD_NONE);
}

static void test_question_timeouts(void)
{
    gb_question_t q;
    gb_question_init(&q);
    (void)gb_question_begin(&q, "call_2", 0);
    expect("never spoken: expires", gb_question_expired(&q, MS(GB_QUESTION_SPEAK_MS) + 1) && !gb_question_active(&q));
    (void)gb_question_begin(&q, "call_2", 0);
    gb_question_spoken(&q, MS(100));
    expect("no reply: expires after the window", !gb_question_expired(&q, MS(100 + GB_QUESTION_REPLY_MS)) &&
                                                     gb_question_expired(&q, MS(100 + GB_QUESTION_REPLY_MS) + 1));
    expect("expires once", !gb_question_expired(&q, MS(100000)));
    (void)gb_question_begin(&q, "call_2", 0);
    gb_question_spoken(&q, 0);
    (void)gb_question_commit(&q, MS(1000));
    expect("no transcript: expires", gb_question_expired(&q, MS(1000 + GB_QUESTION_TRANSCRIPT_MS) + 1));
    gb_question_init(&q);
    (void)gb_question_begin(&q, "call_3", 0);
    gb_question_cancel(&q);
    expect("cancel ends it", !gb_question_active(&q) && !gb_question_expired(&q, MS(999999)));
}

static void test_question_limit(void)
{
    gb_question_t q;
    gb_question_init(&q);
    for (int i = 0; i < GB_QUESTION_MAX; i++) {
        expect("question within the limit", gb_question_begin(&q, "call_9", MS(i)) == GB_Q_OK);
        gb_question_cancel(&q);
    }
    expect("one more for the same ask is over the limit",
           gb_question_begin(&q, "call_9", MS(10)) == GB_Q_LIMIT && !gb_question_active(&q));
    expect("another ask starts its own count", gb_question_begin(&q, "call_10", MS(11)) == GB_Q_OK && q.asked == 1);
}

static void test_wait_pick(void)
{
    gb_wait_kind_t empty[GB_WAIT_SLOTS] = {GB_WAIT_EMPTY, GB_WAIT_EMPTY};
    gb_wait_kind_t two_progress[GB_WAIT_SLOTS] = {GB_WAIT_PROGRESS, GB_WAIT_PROGRESS};
    gb_wait_kind_t q_then_p[GB_WAIT_SLOTS] = {GB_WAIT_QUESTION, GB_WAIT_PROGRESS};
    gb_wait_kind_t two_q[GB_WAIT_SLOTS] = {GB_WAIT_QUESTION, GB_WAIT_QUESTION};
    expect("room: append", gb_wait_pick(empty, GB_WAIT_PROGRESS) == GB_WAIT_APPEND);
    expect("full: progress never evicts", gb_wait_pick(two_progress, GB_WAIT_PROGRESS) == GB_WAIT_REFUSE);
    expect("full: a question evicts the oldest progress line", gb_wait_pick(two_progress, GB_WAIT_QUESTION) == 0);
    expect("full: a question evicts progress, not a question", gb_wait_pick(q_then_p, GB_WAIT_QUESTION) == 1);
    expect("full of questions: the oldest goes", gb_wait_pick(two_q, GB_WAIT_QUESTION) == 0);
    expect("empty kind refused", gb_wait_pick(empty, GB_WAIT_EMPTY) == GB_WAIT_REFUSE);
}

static void test_turn_log(void)
{
    gb_turn_log_t log;
    gb_turn_log_init(&log);
    char out[GB_HISTORY_JSON_MAX];
    expect("empty history is []", gb_turn_log_json(&log, GB_TURN_SLOTS, out, sizeof(out)) == 2 &&
                                      strcmp(out, "[]") == 0);
    expect("no user turn yet", strcmp(gb_turn_log_last_user(&log), "") == 0);
    gb_turn_log_add(&log, true, "  what's \"up\"\n ");
    gb_turn_log_add(&log, false, "GROKY_SAY: Not much.");
    gb_turn_log_add(&log, true, "   ");
    int n = gb_turn_log_json(&log, GB_TURN_SLOTS, out, sizeof(out));
    expect("history is escaped, oldest first, tag stripped, blanks skipped",
           n > 0 && strcmp(out, "[{\"role\":\"user\",\"text\":\"what's \\\"up\\\"\"},"
                                "{\"role\":\"assistant\",\"text\":\"Not much.\"}]") == 0);
    expect("last user turn", strcmp(gb_turn_log_last_user(&log), "what's \"up\"") == 0);
    for (int i = 0; i < 20; i++) {
        char line[32];
        snprintf(line, sizeof(line), "turn %d", i);
        gb_turn_log_add(&log, i % 2 == 0, line);
    }
    n = gb_turn_log_json(&log, GB_TURN_SLOTS, out, sizeof(out));
    expect("only the last eight are kept", n > 0 && strstr(out, "turn 11") == NULL && strstr(out, "turn 12") != NULL &&
                                               strstr(out, "turn 19") != NULL);
    expect("newest user turn", strcmp(gb_turn_log_last_user(&log), "turn 18") == 0);
    n = gb_turn_log_json(&log, 2, out, sizeof(out));
    expect("max turns bounds the list", n > 0 && strstr(out, "turn 17") == NULL && strstr(out, "turn 18") != NULL);
    char tiny[60];
    n = gb_turn_log_json(&log, GB_TURN_SLOTS, tiny, sizeof(tiny));
    expect("a short buffer keeps only the newest that fit", n > 0 && tiny[0] == '[' && tiny[n - 1] == ']' &&
                                                               strstr(tiny, "turn 19") != NULL);
    char none[3];
    expect("a buffer for [] only", gb_turn_log_json(&log, GB_TURN_SLOTS, none, sizeof(none)) == 2);
    expect("no room at all", gb_turn_log_json(&log, GB_TURN_SLOTS, none, 2) == -1);
}

static void test_turn_clip(void)
{
    gb_turn_log_t log;
    gb_turn_log_init(&log);
    char big[600];
    memset(big, 'x', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    gb_turn_log_add(&log, true, big);
    expect("long turn clipped", strlen(gb_turn_log_last_user(&log)) == GB_TURN_TEXT_MAX - 1);
    char utf[GB_TURN_TEXT_MAX + 8];
    memset(utf, 'a', GB_TURN_TEXT_MAX - 2);
    utf[GB_TURN_TEXT_MAX - 2] = (char)0xC3;
    utf[GB_TURN_TEXT_MAX - 1] = (char)0xA9;
    utf[GB_TURN_TEXT_MAX] = '\0';
    gb_turn_log_add(&log, true, utf);
    expect("clip never splits a UTF-8 character", strlen(gb_turn_log_last_user(&log)) == GB_TURN_TEXT_MAX - 2);
    gb_turn_log_add(&log, true, "tab\there");
    expect("control characters become spaces", strcmp(gb_turn_log_last_user(&log), "tab here") == 0);
}

static void test_device_name(void)
{
    char out[GB_DEVICE_NAME_MAX];
    expect("default name kept", gb_device_name("Groky", out, sizeof(out)) && strcmp(out, "Groky") == 0);
    expect("spaces and dashes ok", gb_device_name("Groky Kitchen-2", out, sizeof(out)) &&
                                       strcmp(out, "Groky Kitchen-2") == 0);
    expect("quotes fall back", !gb_device_name("a\"b", out, sizeof(out)) && strcmp(out, "Groky") == 0);
    expect("empty falls back", !gb_device_name("", out, sizeof(out)) && strcmp(out, "Groky") == 0);
    expect("NULL falls back", !gb_device_name(NULL, out, sizeof(out)) && strcmp(out, "Groky") == 0);
    expect("too long falls back",
           !gb_device_name("abcdefghijabcdefghijabcdefghijabc", out, sizeof(out)) && strcmp(out, "Groky") == 0);
}

int main(void)
{
    test_kinds();
    test_rid();
    test_progress();
    test_question_flow();
    test_question_timeouts();
    test_question_limit();
    test_wait_pick();
    test_turn_log();
    test_turn_clip();
    test_device_name();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("all grokbot_turns tests passed\n");
    return 0;
}
