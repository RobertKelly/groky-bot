/* Host test for main/local_timers.c (voice timers on Groky): create /
 * cancel answers and the "timer" show frame.
 * gcc -Wall -Werror -Wextra -I main tests/test_local_timers.c main/local_timers.c main/tool_plan.c */
#include "local_timers.h"

#include <stdio.h>
#include <string.h>

static int g_fail;
static int g_checks;

#define CHECK(cond)                                                         \
    do {                                                                    \
        g_checks++;                                                         \
        if (!(cond)) {                                                      \
            fprintf(stderr, "%s:%d: FAIL %s\n", __FILE__, __LINE__, #cond); \
            g_fail++;                                                       \
        }                                                                   \
    } while (0)

static void test_check(void)
{
    char l[LOCAL_TIMER_LABEL_MAX];
    CHECK(local_timer_check("Tea", 300, l, sizeof(l)) == NULL && strcmp(l, "Tea") == 0);
    CHECK(local_timer_check("  pasta \n", 1, l, sizeof(l)) == NULL && strcmp(l, "pasta") == 0);
    CHECK(local_timer_check("x", 86400, l, sizeof(l)) == NULL);
    /* The original limits and messages. */
    CHECK(strcmp(local_timer_check("Tea", 0, l, sizeof(l)), "seconds") == 0 && l[0] == '\0');
    CHECK(strcmp(local_timer_check("Tea", -5, l, sizeof(l)), "seconds") == 0);
    CHECK(strcmp(local_timer_check("Tea", 86401, l, sizeof(l)), "seconds") == 0);
    CHECK(strcmp(local_timer_check("", 60, l, sizeof(l)), "label") == 0);
    CHECK(strcmp(local_timer_check("   \t", 60, l, sizeof(l)), "label") == 0);
    CHECK(strcmp(local_timer_check(NULL, 60, l, sizeof(l)), "label") == 0);
    /* Seconds are checked first. */
    CHECK(strcmp(local_timer_check("", 0, l, sizeof(l)), "seconds") == 0);
    /* Long labels are clipped to what the face shows, on a UTF-8 boundary. */
    char longl[200];
    memset(longl, 'a', sizeof(longl) - 1);
    longl[sizeof(longl) - 1] = '\0';
    CHECK(local_timer_check(longl, 60, l, sizeof(l)) == NULL && strlen(l) == LOCAL_TIMER_LABEL_MAX - 1);
    char utf[LOCAL_TIMER_LABEL_MAX + 8];
    memset(utf, 'a', 46);
    memcpy(utf + 46, "\xc3\xa9\xc3\xa9", 5); /* "éé": the first é straddles byte 47 */
    CHECK(local_timer_check(utf, 60, l, sizeof(l)) == NULL && strlen(l) == 46);
    /* A smaller out buffer clips further. */
    char small[8];
    CHECK(local_timer_check("breadmaking", 60, small, sizeof(small)) == NULL && strcmp(small, "breadma") == 0);
    CHECK(strcmp(local_timer_check("Tea", 60, NULL, 0), "label") == 0);
}

static void test_id(void)
{
    char id[LOCAL_TIMER_ID_MAX];
    local_timer_id(0x0badf00du, id);
    CHECK(strcmp(id, "0badf00d") == 0);
    local_timer_id(0, id);
    CHECK(strcmp(id, "00000000") == 0);
    local_timer_id(0xffffffffu, id);
    CHECK(strcmp(id, "ffffffff") == 0 && strlen(id) == 8);
}

static void test_duration(void)
{
    char d[48];
    CHECK(local_timer_duration(45, d, sizeof(d)) > 0 && strcmp(d, "45 seconds") == 0);
    CHECK(local_timer_duration(1, d, sizeof(d)) > 0 && strcmp(d, "1 seconds") == 0); /* as originally said */
    CHECK(local_timer_duration(60, d, sizeof(d)) > 0 && strcmp(d, "1 minute") == 0);
    CHECK(local_timer_duration(300, d, sizeof(d)) > 0 && strcmp(d, "5 minutes") == 0);
    CHECK(local_timer_duration(125, d, sizeof(d)) > 0 && strcmp(d, "2 minutes and 5 seconds") == 0);
    CHECK(local_timer_duration(86400, d, sizeof(d)) > 0 && strcmp(d, "1440 minutes") == 0);
    CHECK(local_timer_duration(125, d, 5) == -1 && d[0] == '\0');
}

static void test_json(void)
{
    char out[LOCAL_TIMER_JSON_MAX];
    const int64_t t0 = 1766000000;
    int n = local_timer_show_json("0badf00d", "Tea", 300, t0, out, sizeof(out));
    CHECK(n > 0 && strcmp(out, "{\"v\":1,\"type\":\"timer\",\"id\":\"0badf00d\",\"label\":\"Tea\",\"seconds\":300,"
                               "\"started_at\":1766000000,\"priority\":\"normal\"}") == 0);
    CHECK(local_timer_clear_json("0badf00d", out, sizeof(out)) > 0 &&
          strcmp(out, "{\"v\":1,\"type\":\"clear\",\"id\":\"0badf00d\"}") == 0);

    n = local_timer_set_json("0badf00d", "Tea", 300, t0, t0 + 10, out, sizeof(out));
    CHECK(n > 0 && (size_t)n == strlen(out));
    CHECK(strcmp(out,
                 "{\"id\":\"0badf00d\",\"timer\":{\"v\":1,\"type\":\"timer\",\"id\":\"0badf00d\",\"label\":\"Tea\","
                 "\"seconds\":300,\"started_at\":1766000000,\"priority\":\"normal\",\"remaining_s\":290,"
                 "\"device\":\"groky\"},\"message\":{\"v\":1,\"type\":\"timer\",\"id\":\"0badf00d\",\"label\":\"Tea\","
                 "\"seconds\":300,\"started_at\":1766000000,\"priority\":\"normal\"},"
                 "\"function_call_output\":\"Timer 'Tea' is set for 5 minutes. Tell the person that, in one short "
                 "sentence.\"}") == 0);
    /* remaining_s stays in 0..seconds. */
    CHECK(local_timer_set_json("a", "Tea", 300, t0, t0 + 999, out, sizeof(out)) > 0 &&
          strstr(out, "\"remaining_s\":0,") != NULL);
    CHECK(local_timer_set_json("a", "Tea", 300, t0, t0 - 50, out, sizeof(out)) > 0 &&
          strstr(out, "\"remaining_s\":300,") != NULL);
    /* Labels are JSON-escaped everywhere they appear. */
    CHECK(local_timer_set_json("a", "the \"big\" one\\", 60, t0, t0, out, sizeof(out)) > 0 &&
          strstr(out, "\"label\":\"the \\\"big\\\" one\\\\\"") != NULL &&
          strstr(out, "Timer 'the \\\"big\\\" one\\\\' is set for 1 minute.") != NULL);
    /* The longest label fits LOCAL_TIMER_JSON_MAX even if every byte escapes. */
    char worst[LOCAL_TIMER_LABEL_MAX];
    memset(worst, '"', sizeof(worst) - 1);
    worst[sizeof(worst) - 1] = '\0';
    CHECK(local_timer_set_json("ffffffff", worst, 86399, t0, t0, out, sizeof(out)) > 0);
    CHECK(local_timer_set_json("a", "Tea", 300, t0, t0, out, 50) == -1 && out[0] == '\0');
    CHECK(local_timer_set_json("", "Tea", 300, t0, t0, out, sizeof(out)) == -1);
    CHECK(local_timer_set_json("a", NULL, 300, t0, t0, out, sizeof(out)) == -1);

    CHECK(local_timer_cancel_json("0badf00d", "Tea", out, sizeof(out)) > 0 &&
          strcmp(out, "{\"ok\":true,\"id\":\"0badf00d\",\"function_call_output\":\"Cancelled the Tea timer. "
                      "Say that briefly.\"}") == 0);
    CHECK(local_timer_cancel_json("a", "Tea", out, 20) == -1);
    CHECK(local_timer_error_json("seconds", out, sizeof(out)) > 0 && strcmp(out, "{\"error\":\"seconds\"}") == 0);
    CHECK(local_timer_error_json(NULL, out, sizeof(out)) == -1);
}

static void test_table(void)
{
    local_timer_table_t t;
    memset(&t, 0, sizeof(t));
    char label[LOCAL_TIMER_LABEL_MAX];
    CHECK(local_timer_table_find(&t, "0badf00d") == NULL);
    CHECK(local_timer_table_add(&t, "0badf00d", "Tea", 1000));
    const local_timer_slot_t *s = local_timer_table_find(&t, "0badf00d");
    CHECK(s != NULL && strcmp(s->label, "Tea") == 0 && s->deadline == 1000);
    /* Same id twice is refused (the caller picks another). */
    CHECK(!local_timer_table_add(&t, "0badf00d", "Other", 2000));
    /* Ids longer than the 8-character shape, empty or NULL never match. */
    CHECK(!local_timer_table_add(&t, "123456789", "x", 1));
    CHECK(!local_timer_table_add(&t, "", "x", 1));
    CHECK(local_timer_table_find(&t, NULL) == NULL && local_timer_table_find(&t, "") == NULL);
    CHECK(local_timer_table_find(&t, "0BADF00D") == NULL);
    CHECK(local_timer_table_remove(&t, "0badf00d", label, sizeof(label)) && strcmp(label, "Tea") == 0);
    CHECK(local_timer_table_find(&t, "0badf00d") == NULL);
    CHECK(!local_timer_table_remove(&t, "0badf00d", label, sizeof(label)) && label[0] == '\0');
    /* Full: the oldest deadline makes room. */
    for (int i = 0; i < LOCAL_TIMER_SLOTS; i++) {
        char id[LOCAL_TIMER_ID_MAX];
        local_timer_id((uint32_t)i, id);
        CHECK(local_timer_table_add(&t, id, "T", 100 + (i == 3 ? -50 : i)));
    }
    CHECK(local_timer_table_add(&t, "aaaaaaaa", "New", 500));
    CHECK(local_timer_table_find(&t, "00000003") == NULL);
    CHECK(local_timer_table_find(&t, "00000000") != NULL && local_timer_table_find(&t, "aaaaaaaa") != NULL);
    CHECK(!local_timer_table_add(NULL, "a", "x", 1));
}

/* ---- cancel by name, list, and timer requests sent to Grok Bot --------- */

static local_timer_pick_t pick(const local_timer_table_t *t, const char *q, int64_t now, char *id)
{
    char label[LOCAL_TIMER_LABEL_MAX];
    return local_timer_table_pick(t, q, now, id, label, sizeof(label));
}

static void test_pick(void)
{
    local_timer_table_t t = {0};
    char id[LOCAL_TIMER_ID_MAX];
    const int64_t now = 1000;
    CHECK(local_timer_table_add(&t, "0badf00d", "Pasta", now + 300));
    CHECK(local_timer_table_add(&t, "1234abcd", "Tea", now + 60));
    CHECK(local_timer_table_add(&t, "deadbeef", "Eggs", now - 5)); /* already rang */
    CHECK(local_timer_table_running(&t, now) == 2);

    /* By id, in either case; an id still matches a timer that rang. */
    CHECK(pick(&t, "1234abcd", now, id) == LOCAL_TIMER_PICK_ONE && strcmp(id, "1234abcd") == 0);
    CHECK(pick(&t, " 1234ABCD ", now, id) == LOCAL_TIMER_PICK_ONE && strcmp(id, "1234abcd") == 0);
    CHECK(pick(&t, "deadbeef", now, id) == LOCAL_TIMER_PICK_ONE && strcmp(id, "deadbeef") == 0);
    /* An 8-hex id this Groky did not hand out is not a local timer. */
    CHECK(pick(&t, "ffffffff", now, id) == LOCAL_TIMER_PICK_NOT_LOCAL && id[0] == '\0');
    CHECK(pick(&t, "FFFFFFFF", now, id) == LOCAL_TIMER_PICK_NOT_LOCAL);

    /* By name: any case, "the"/"my" and a trailing "timer" ignored. */
    CHECK(pick(&t, "pasta", now, id) == LOCAL_TIMER_PICK_ONE && strcmp(id, "0badf00d") == 0);
    CHECK(pick(&t, "The Pasta Timer", now, id) == LOCAL_TIMER_PICK_ONE && strcmp(id, "0badf00d") == 0);
    CHECK(pick(&t, "my tea timer!", now, id) == LOCAL_TIMER_PICK_ONE && strcmp(id, "1234abcd") == 0);
    char label[LOCAL_TIMER_LABEL_MAX];
    CHECK(local_timer_table_pick(&t, "tea", now, id, label, sizeof(label)) == LOCAL_TIMER_PICK_ONE &&
          strcmp(label, "Tea") == 0);
    /* A name that matches nothing running, including one that already rang. */
    CHECK(pick(&t, "pizza", now, id) == LOCAL_TIMER_PICK_NONE);
    CHECK(pick(&t, "eggs", now, id) == LOCAL_TIMER_PICK_NONE);

    /* No name: the only running timer; several: ask which; none: nothing. */
    local_timer_table_t one = {0};
    CHECK(local_timer_table_add(&one, "0badf00d", "Pasta", now + 300));
    CHECK(local_timer_table_add(&one, "deadbeef", "Eggs", now - 5));
    CHECK(pick(&one, "", now, id) == LOCAL_TIMER_PICK_ONE && strcmp(id, "0badf00d") == 0);
    CHECK(pick(&one, NULL, now, id) == LOCAL_TIMER_PICK_ONE && strcmp(id, "0badf00d") == 0);
    CHECK(pick(&one, "the timer", now, id) == LOCAL_TIMER_PICK_ONE && strcmp(id, "0badf00d") == 0);
    CHECK(pick(&one, "it", now, id) == LOCAL_TIMER_PICK_ONE && strcmp(id, "0badf00d") == 0);
    CHECK(pick(&t, "", now, id) == LOCAL_TIMER_PICK_MANY);
    CHECK(pick(&t, "timer", now, id) == LOCAL_TIMER_PICK_MANY);
    local_timer_table_t none = {0};
    CHECK(pick(&none, "", now, id) == LOCAL_TIMER_PICK_NONE);
    CHECK(pick(NULL, "pasta", now, id) == LOCAL_TIMER_PICK_NONE);

    /* Two timers with the same name: ask which. */
    CHECK(local_timer_table_add(&t, "55555555", "pasta", now + 900));
    CHECK(pick(&t, "pasta", now, id) == LOCAL_TIMER_PICK_MANY);
    CHECK(local_timer_table_remove(&t, "55555555", NULL, 0));

    /* Once cancelled, the name no longer matches. */
    CHECK(local_timer_table_remove(&t, "0badf00d", NULL, 0));
    CHECK(pick(&t, "pasta", now, id) == LOCAL_TIMER_PICK_NONE);
    CHECK(pick(&t, "", now, id) == LOCAL_TIMER_PICK_ONE && strcmp(id, "1234abcd") == 0);
}

static void test_list_and_miss(void)
{
    local_timer_table_t t = {0};
    char out[LOCAL_TIMER_JSON_MAX];
    const int64_t now = 1000;
    CHECK(local_timer_list_json(&t, now, out, sizeof(out)) > 0);
    CHECK(strcmp(out, "{\"timers\":[],\"function_call_output\":\"No timers are running. Say that briefly.\"}") == 0);
    CHECK(local_timer_table_add(&t, "0badf00d", "Pasta", now + 300));
    CHECK(local_timer_table_add(&t, "1234abcd", "Tea", now + 60));
    CHECK(local_timer_table_add(&t, "deadbeef", "Eggs", now - 5));
    int n = local_timer_list_json(&t, now, out, sizeof(out));
    CHECK(n > 0 && (size_t)n == strlen(out));
    CHECK(strstr(out, "\"timers\":[{\"id\":\"0badf00d\",\"label\":\"Pasta\",\"remaining_s\":300},"
                      "{\"id\":\"1234abcd\",\"label\":\"Tea\",\"remaining_s\":60}]") != NULL);
    CHECK(strstr(out, "Eggs") == NULL);
    CHECK(strstr(out, "\"function_call_output\":\"the Pasta timer (") != NULL);
    CHECK(strstr(out, " and the Tea timer (") != NULL);
    CHECK(strstr(out, " are running. Say that briefly.\"}") != NULL);

    CHECK(local_timer_cancel_miss_json(&t, now, false, out, sizeof(out)) > 0);
    CHECK(strstr(out, "{\"ok\":false,\"error\":\"not found\"") == out);
    CHECK(strstr(out, "No timer by that name is running. Running: the Pasta timer (") != NULL);
    CHECK(local_timer_cancel_miss_json(&t, now, true, out, sizeof(out)) > 0);
    CHECK(strstr(out, "{\"ok\":false,\"error\":\"ambiguous\"") == out);
    CHECK(strstr(out, "Several timers are running: ") != NULL);
    CHECK(strstr(out, "Ask which one to cancel.\"}") != NULL);
    local_timer_table_t none = {0};
    CHECK(local_timer_cancel_miss_json(&none, now, false, out, sizeof(out)) > 0);
    CHECK(strstr(out, "No timers are running. Say that briefly.") != NULL);
    /* Too small a buffer is reported, not overrun. */
    char small[8];
    CHECK(local_timer_list_json(&t, now, small, sizeof(small)) < 0);
    CHECK(local_timer_cancel_miss_json(&t, now, true, small, sizeof(small)) < 0);
}

static local_timer_req_t kind(const char *req, char *target, size_t cap)
{
    return local_timer_request_kind(req, target, cap);
}

static void test_request_kind(void)
{
    char tg[LOCAL_TIMER_LABEL_MAX * 2];
    CHECK(kind("cancel the pasta timer", tg, sizeof(tg)) == LOCAL_TIMER_REQ_CANCEL && strcmp(tg, "pasta") == 0);
    CHECK(kind("Please stop my Tea timer.", tg, sizeof(tg)) == LOCAL_TIMER_REQ_CANCEL && strcmp(tg, "tea") == 0);
    CHECK(kind("cancel the timer called pasta", tg, sizeof(tg)) == LOCAL_TIMER_REQ_CANCEL && strcmp(tg, "pasta") == 0);
    CHECK(kind("cancel my timer", tg, sizeof(tg)) == LOCAL_TIMER_REQ_CANCEL && tg[0] == '\0');
    CHECK(kind("turn off the pasta timer", tg, sizeof(tg)) == LOCAL_TIMER_REQ_CANCEL && strcmp(tg, "pasta") == 0);
    CHECK(kind("what timers are running", tg, sizeof(tg)) == LOCAL_TIMER_REQ_LIST);
    CHECK(kind("list my timers", tg, sizeof(tg)) == LOCAL_TIMER_REQ_LIST);
    CHECK(kind("how much time is left on the pasta timer", tg, sizeof(tg)) == LOCAL_TIMER_REQ_LIST);
    /* Not Groky's timers: Grok Bot keeps these. */
    CHECK(kind("set a timer for 5 minutes", tg, sizeof(tg)) == LOCAL_TIMER_REQ_NONE);
    CHECK(kind("cancel all timers", tg, sizeof(tg)) == LOCAL_TIMER_REQ_NONE);
    CHECK(kind("cancel both timers", tg, sizeof(tg)) == LOCAL_TIMER_REQ_NONE);
    CHECK(kind("cancel the pasta timer and tell me the weather", tg, sizeof(tg)) == LOCAL_TIMER_REQ_NONE);
    CHECK(kind("cancel my alarm", tg, sizeof(tg)) == LOCAL_TIMER_REQ_NONE);
    CHECK(kind("cancel the timer reminder", tg, sizeof(tg)) == LOCAL_TIMER_REQ_NONE);
    CHECK(kind("cancel the pasta", tg, sizeof(tg)) == LOCAL_TIMER_REQ_NONE);
    CHECK(kind("what's the weather", tg, sizeof(tg)) == LOCAL_TIMER_REQ_NONE);
    CHECK(kind("the timer", tg, sizeof(tg)) == LOCAL_TIMER_REQ_NONE);
    CHECK(kind("", tg, sizeof(tg)) == LOCAL_TIMER_REQ_NONE);
    CHECK(kind(NULL, tg, sizeof(tg)) == LOCAL_TIMER_REQ_NONE);
    char big[400];
    memset(big, 'a', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    memcpy(big, "cancel the pasta timer ", 23);
    CHECK(kind(big, tg, sizeof(tg)) == LOCAL_TIMER_REQ_NONE);
    /* A short target buffer is not overrun. */
    char tiny[3];
    CHECK(kind("cancel the pasta timer", tiny, sizeof(tiny)) == LOCAL_TIMER_REQ_CANCEL && strlen(tiny) <= 2);
    CHECK(strstr(LOCAL_TIMER_INSTRUCTIONS, "Never use ask_grok_bot for timers") != NULL);
}

int main(void)
{
    test_check();
    test_id();
    test_duration();
    test_json();
    test_table();
    test_pick();
    test_list_and_miss();
    test_request_kind();
    if (g_fail != 0) {
        fprintf(stderr, "test_local_timers: %d of %d checks failed\n", g_fail, g_checks);
        return 1;
    }
    printf("test_local_timers: %d checks passed\n", g_checks);
    return 0;
}
