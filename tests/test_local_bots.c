/* Host tests for main/local_bots.c: named-bot voice tools straight to Grok Bot
 * (grokbot_direct): which planned calls are bot calls, the question text,
 * the webhook body's "bot" field and the session.update extras
 * (docs/LOCAL_NOTES.md), plus (section 5) notes, reminders and briefings
 * kept by Grok Bot. */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "local_bots.h"
#include "tool_plan.h"

static int failures;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            fprintf(stderr, "%s:%d: FAIL %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                 \
        }                                                               \
    } while (0)

/* ---- which calls ------------------------------------------------------------ */

static void test_tools(void)
{
    CHECK(local_bots_tool("ask_bot"));
    CHECK(local_bots_tool("list_bots"));
    CHECK(local_bots_tool("set_default_bot"));
    CHECK(local_bots_tool("bot_status"));
    const char *others[] = {"ask_grok_bot", "note", "read_notes", "remind_me", "get_briefing", "set_output",
                            "get_time", "set_timer", "control_home", "", "ask_bot ", "Ask_bot"};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        CHECK(!local_bots_tool(others[i]));
    }
    CHECK(!local_bots_tool(NULL));
}

/* The classifier agrees with the paths tool_plan_make really builds. */
static local_bots_call_t plan_call(const char *name, const char *bot, const char *request)
{
    tool_args_t a = {.bot = bot, .request = request, .text = "milk", .when = "at 5"};
    tool_plan_t plan;
    if (!tool_plan_make(name, &a, &plan)) {
        return (local_bots_call_t)-1;
    }
    return local_bots_call(plan.get, plan.path);
}

static void test_classify(void)
{
    CHECK(plan_call("ask_bot", "Helper Bot", "what is new") == LOCAL_BOTS_CALL_ASK);
    CHECK(plan_call("ask_bot", "home", "lights?") == LOCAL_BOTS_CALL_ASK);
    CHECK(plan_call("list_bots", NULL, NULL) == LOCAL_BOTS_CALL_LIST);
    CHECK(plan_call("set_default_bot", "Helper Bot", NULL) == LOCAL_BOTS_CALL_DEFAULT);
    CHECK(plan_call("bot_status", NULL, NULL) == LOCAL_BOTS_CALL_STATUS);
    CHECK(plan_call("bot_status", "Helper Bot", NULL) == LOCAL_BOTS_CALL_STATUS);
    /* Bots named like the fixed paths are still asks. */
    CHECK(plan_call("ask_bot", "default", "hi") == LOCAL_BOTS_CALL_ASK);
    CHECK(plan_call("ask_bot", "status", "hi") == LOCAL_BOTS_CALL_ASK);
    /* Other planned tools are not bot calls. */
    CHECK(plan_call("note", NULL, NULL) == LOCAL_BOTS_CALL_NONE);
    CHECK(plan_call("read_notes", NULL, NULL) == LOCAL_BOTS_CALL_NONE);
    CHECK(plan_call("remind_me", NULL, NULL) == LOCAL_BOTS_CALL_NONE);
    CHECK(plan_call("get_briefing", NULL, NULL) == LOCAL_BOTS_CALL_NONE);
    CHECK(plan_call("set_output", NULL, NULL) == (local_bots_call_t)-1);

    /* Method matters. */
    CHECK(local_bots_call(false, "/v1/bots") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_call(true, "/v1/bots/default") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_call(true, "/v1/bots/home/ask") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_call(false, "/v1/bots/status") == LOCAL_BOTS_CALL_NONE);
    /* Odd paths. */
    CHECK(local_bots_call(false, "/v1/bots//ask") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_call(false, "/v1/bots/a/b/ask") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_call(false, "/v1/bots/ask") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_call(false, "/v1/bots/home/asks") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_call(true, "/v1/bots/statusx") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_call(true, "/v1/bots/") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_call(true, "/v1/notes") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_call(false, "/v1/output") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_call(true, NULL) == LOCAL_BOTS_CALL_NONE);
}

/* ---- names and questions ------------------------------------------------------ */

static void test_name(void)
{
    char out[LOCAL_BOTS_NAME_MAX];
    CHECK(local_bots_name("  Helper Bot\t ", out, sizeof(out)) && strcmp(out, "Helper Bot") == 0);
    /* As given: no slug, case and inner spacing kept. */
    CHECK(local_bots_name("Home_Bot  Two", out, sizeof(out)) && strcmp(out, "Home_Bot  Two") == 0);
    CHECK(!local_bots_name("   ", out, sizeof(out)) && out[0] == '\0');
    CHECK(!local_bots_name("", out, sizeof(out)) && out[0] == '\0');
    CHECK(!local_bots_name(NULL, out, sizeof(out)) && out[0] == '\0');
    /* Too long: false and "". */
    char small[6];
    CHECK(!local_bots_name("Helper Bot", small, sizeof(small)) && small[0] == '\0');
    CHECK(local_bots_name(" Panda ", small, sizeof(small)) && strcmp(small, "Panda") == 0);
    CHECK(!local_bots_name("x", NULL, 4));
}

static void test_question(void)
{
    char out[256];
    CHECK(local_bots_question(LOCAL_BOTS_CALL_ASK, "Helper Bot", "What is on my list?", out, sizeof(out)) > 0 &&
          strcmp(out, "What is on my list?") == 0);
    CHECK(local_bots_question(LOCAL_BOTS_CALL_ASK, "", "hi", out, sizeof(out)) == -1 && out[0] == '\0');
    CHECK(local_bots_question(LOCAL_BOTS_CALL_ASK, "Helper Bot", NULL, out, sizeof(out)) == -1);
    CHECK(local_bots_question(LOCAL_BOTS_CALL_ASK, "Helper Bot", "", out, sizeof(out)) == -1);
    CHECK(local_bots_question(LOCAL_BOTS_CALL_LIST, NULL, NULL, out, sizeof(out)) > 0 &&
          strcmp(out, "Which bots can I ask?") == 0);
    CHECK(local_bots_question(LOCAL_BOTS_CALL_STATUS, NULL, NULL, out, sizeof(out)) > 0 &&
          strcmp(out, "What did my bots say recently, and is anything waiting to be heard?") == 0);
    CHECK(local_bots_question(LOCAL_BOTS_CALL_STATUS, "", NULL, out, sizeof(out)) > 0 &&
          strcmp(out, "What did my bots say recently, and is anything waiting to be heard?") == 0);
    CHECK(local_bots_question(LOCAL_BOTS_CALL_STATUS, "Helper Bot", NULL, out, sizeof(out)) > 0 &&
          strcmp(out, "What did Helper Bot say recently, and is anything from it waiting to be heard?") == 0);
    CHECK(local_bots_question(LOCAL_BOTS_CALL_DEFAULT, "Helper Bot", NULL, out, sizeof(out)) > 0 &&
          strcmp(out, "Make Helper Bot my default bot from now on.") == 0);
    CHECK(local_bots_question(LOCAL_BOTS_CALL_DEFAULT, NULL, NULL, out, sizeof(out)) == -1 && out[0] == '\0');
    CHECK(local_bots_question(LOCAL_BOTS_CALL_NONE, "x", "y", out, sizeof(out)) == -1);
    /* Too small. */
    CHECK(local_bots_question(LOCAL_BOTS_CALL_LIST, NULL, NULL, out, 10) == -1 && out[0] == '\0');
    int n = local_bots_question(LOCAL_BOTS_CALL_LIST, NULL, NULL, out, strlen("Which bots can I ask?") + 1);
    CHECK(n == (int)strlen("Which bots can I ask?"));
    CHECK(local_bots_question(LOCAL_BOTS_CALL_LIST, NULL, NULL, NULL, 10) == -1);
}

static void test_body_bot(void)
{
    CHECK(strcmp(local_bots_body_bot(LOCAL_BOTS_CALL_ASK, "Helper Bot"), "Helper Bot") == 0);
    CHECK(strcmp(local_bots_body_bot(LOCAL_BOTS_CALL_DEFAULT, "Helper Bot"), "Helper Bot") == 0);
    CHECK(strcmp(local_bots_body_bot(LOCAL_BOTS_CALL_STATUS, "Helper Bot"), "Helper Bot") == 0);
    CHECK(local_bots_body_bot(LOCAL_BOTS_CALL_STATUS, "") == NULL);
    CHECK(local_bots_body_bot(LOCAL_BOTS_CALL_STATUS, NULL) == NULL);
    CHECK(local_bots_body_bot(LOCAL_BOTS_CALL_LIST, "Helper Bot") == NULL);
    CHECK(local_bots_body_bot(LOCAL_BOTS_CALL_NONE, "Helper Bot") == NULL);
}

/* ---- webhook body ------------------------------------------------------------- */

/* What local_mode_grokbot_body builds for ask_grok_bot. */
#define BASE                                                                                     \
    "{\"request_id\":\"call_1\",\"text\":\"What is on my list?\",\"context\":{\"source\":\"groky\"}," \
    "\"callback_url\":\"http://groky.example.ts.net/v1/grokbot/callback\"}"

static void test_add_bot(void)
{
    char body[512];
    snprintf(body, sizeof(body), "%s", BASE);
    int n = local_bots_add_bot(body, sizeof(body), (int)strlen(body), "Helper Bot");
    const char *want = "{\"request_id\":\"call_1\",\"text\":\"What is on my list?\",\"context\":{\"source\":\"groky\"},"
                       "\"callback_url\":\"http://groky.example.ts.net/v1/grokbot/callback\",\"bot\":\"Helper Bot\"}";
    CHECK(n == (int)strlen(want) && strcmp(body, want) == 0);

    /* Escaped like every other string in the body. */
    snprintf(body, sizeof(body), "%s", "{\"a\":1}");
    n = local_bots_add_bot(body, sizeof(body), (int)strlen(body), "Pa\"nd\\a\n");
    CHECK(n > 0 && strcmp(body, "{\"a\":1,\"bot\":\"Pa\\\"nd\\\\a\\n\"}") == 0);

    /* Exactly enough room, then one byte short (body unchanged). */
    const char *small_want = "{\"a\":1,\"bot\":\"x\"}";
    char tight[32];
    snprintf(tight, sizeof(tight), "{\"a\":1}");
    CHECK(local_bots_add_bot(tight, strlen(small_want) + 1, 7, "x") == (int)strlen(small_want) &&
          strcmp(tight, small_want) == 0);
    snprintf(tight, sizeof(tight), "{\"a\":1}");
    CHECK(local_bots_add_bot(tight, strlen(small_want), 7, "x") == -1 && strcmp(tight, "{\"a\":1}") == 0);
    snprintf(tight, sizeof(tight), "{\"a\":1}");
    CHECK(local_bots_add_bot(tight, 10, 7, "x") == -1 && strcmp(tight, "{\"a\":1}") == 0);

    /* Not an object, empty bot, bad length. */
    snprintf(body, sizeof(body), "[1]");
    CHECK(local_bots_add_bot(body, sizeof(body), 3, "x") == -1 && strcmp(body, "[1]") == 0);
    snprintf(body, sizeof(body), "{}");
    CHECK(local_bots_add_bot(body, sizeof(body), 2, "") == -1 && strcmp(body, "{}") == 0);
    CHECK(local_bots_add_bot(body, sizeof(body), 2, NULL) == -1);
    CHECK(local_bots_add_bot(body, sizeof(body), -1, "x") == -1);
    CHECK(local_bots_add_bot(body, 2, 2, "x") == -1);
    CHECK(local_bots_add_bot(NULL, 10, 2, "x") == -1);
}

/* ---- session.update extras -------------------------------------------------- */

typedef struct {
    const char *names[8];
    size_t count;
} fake_tools_t;

static bool fake_has(void *ctx, const char *name)
{
    const fake_tools_t *t = ctx;
    for (size_t i = 0; i < t->count; i++) {
        if (strcmp(t->names[i], name) == 0) {
            return true;
        }
    }
    return false;
}

static void test_shapes(void)
{
    /* The original tool text, parameters as compact JSON (no spaces). */
    CHECK(strcmp(LOCAL_ASK_BOT_TOOL.name, "ask_bot") == 0);
    CHECK(strcmp(LOCAL_ASK_BOT_TOOL.description,
                 "Ask one of the person's other bots by name, for example when they say 'ask the home bot' "
                 "or 'check with the calendar bot'. Only for questions meant for that bot, never for general or "
                 "public questions. Call this at once without waiting to speak. "
                 "The spoken answer arrives later.") == 0);
    CHECK(strcmp(LOCAL_ASK_BOT_TOOL.parameters,
                 "{\"type\":\"object\",\"properties\":{\"bot\":{\"type\":\"string\",\"description\":\"The bot to "
                 "ask, by id or name, from list_bots.\"},\"request\":{\"type\":\"string\",\"description\":\"What "
                 "to ask that bot, in one sentence.\"}},\"required\":[\"bot\",\"request\"]}") == 0);
    CHECK(strcmp(LOCAL_LIST_BOTS_TOOL.name, "list_bots") == 0);
    CHECK(strcmp(LOCAL_LIST_BOTS_TOOL.description, "List the bots the person can ask by name.") == 0);
    CHECK(strcmp(LOCAL_LIST_BOTS_TOOL.parameters, "{\"type\":\"object\",\"properties\":{}}") == 0);
    CHECK(strcmp(LOCAL_SET_DEFAULT_BOT_TOOL.name, "set_default_bot") == 0);
    CHECK(strcmp(LOCAL_SET_DEFAULT_BOT_TOOL.description,
                 "Make one of the person's bots the default, so questions that do not name a bot go to it. "
                 "Use it when they say 'use the research bot from now on'.") == 0);
    CHECK(strcmp(LOCAL_SET_DEFAULT_BOT_TOOL.parameters,
                 "{\"type\":\"object\",\"properties\":{\"bot\":{\"type\":\"string\",\"description\":\"The bot id "
                 "or name, from list_bots.\"}},\"required\":[\"bot\"]}") == 0);
    CHECK(strcmp(LOCAL_BOT_STATUS_TOOL.name, "bot_status") == 0);
    /* The original text, except "It returns at once." (the answer comes later). */
    CHECK(strcmp(LOCAL_BOT_STATUS_TOOL.description,
                 "Get what the person's bots said recently and what is waiting to be heard. Use it for 'what did "
                 "I miss' or 'anything from the home bot'. Call this at once without waiting to speak. The spoken "
                 "answer arrives later.") == 0);
    CHECK(strstr(LOCAL_BOT_STATUS_TOOL.description, "returns at once") == NULL);
    CHECK(strcmp(LOCAL_BOT_STATUS_TOOL.parameters,
                 "{\"type\":\"object\",\"properties\":{\"bot\":{\"type\":\"string\",\"description\":\"Optional bot "
                 "id or name. Leave it out for all bots.\"}}}") == 0);
    CHECK(strcmp(LOCAL_BOTS_RULE, "\n- Use ask_bot when the person names another bot, for example 'ask the "
                                  "home bot', and the question is for that bot. Use list_bots when they ask which "
                                  "bots they have. Do not send general or public questions through these tools. "
                                  "Speak as yourself.") == 0);
    CHECK(strstr(LOCAL_BOTS_RULE, "ask_grok_bot") == NULL);
    CHECK(strcmp(LOCAL_BOTS_STATUS_RULE, "\n- Use set_default_bot when the person picks a bot to use from now on. "
                                         "Use bot_status when they ask what they missed or what a bot said.") == 0);
    CHECK(strstr(LOCAL_BOTS_RULE, LOCAL_BOTS_RULE_MARK) != NULL);
    CHECK(strstr(LOCAL_BOTS_STATUS_RULE, LOCAL_BOTS_STATUS_RULE_MARK) != NULL);
}

static void test_extras(void)
{
    local_bots_extras_t ex;
    fake_tools_t none = {{"ask_grok_bot", "get_time"}, 2};

    local_bots_session_extras(fake_has, &none, "Be brief.", &ex);
    CHECK(ex.tool_count == 4);
    CHECK(ex.tools[0] == &LOCAL_ASK_BOT_TOOL && ex.tools[1] == &LOCAL_LIST_BOTS_TOOL &&
          ex.tools[2] == &LOCAL_SET_DEFAULT_BOT_TOOL && ex.tools[3] == &LOCAL_BOT_STATUS_TOOL);
    CHECK(ex.rule_count == 2 && ex.rules[0] == LOCAL_BOTS_RULE && ex.rules[1] == LOCAL_BOTS_STATUS_RULE);

    /* NULL has_tool / instructions: everything. */
    local_bots_session_extras(NULL, NULL, NULL, &ex);
    CHECK(ex.tool_count == 4 && ex.rule_count == 2);

    /* A session that already has them: nothing added twice. */
    fake_tools_t full = {{"ask_grok_bot", "ask_bot", "list_bots", "set_default_bot", "bot_status"}, 5};
    char ins[512];
    snprintf(ins, sizeof(ins), "Be brief.%s%s", LOCAL_BOTS_RULE, LOCAL_BOTS_STATUS_RULE);
    local_bots_session_extras(fake_has, &full, ins, &ex);
    CHECK(ex.tool_count == 0 && ex.rule_count == 0);

    /* Partly there (custom instructions): only what is missing. */
    fake_tools_t some = {{"ask_bot", "bot_status"}, 2};
    local_bots_session_extras(fake_has, &some, "Be brief.", &ex);
    CHECK(ex.tool_count == 2 && ex.tools[0] == &LOCAL_LIST_BOTS_TOOL && ex.tools[1] == &LOCAL_SET_DEFAULT_BOT_TOOL);
    CHECK(ex.rule_count == 2);
    snprintf(ins, sizeof(ins), "Be brief.%s", LOCAL_BOTS_RULE);
    local_bots_session_extras(fake_has, &full, ins, &ex);
    CHECK(ex.tool_count == 0 && ex.rule_count == 1 && ex.rules[0] == LOCAL_BOTS_STATUS_RULE);

    /* Out NULL is a no-op. */
    local_bots_session_extras(fake_has, &none, NULL, NULL);
}


/* ---- Notes, reminders and briefings kept by Grok Bot ------------------------ */

static local_bots_call_t plan_grokbot(const char *name, const char *text, const char *when, char *body, size_t cap)
{
    tool_args_t a = {.text = text, .when = when};
    tool_plan_t plan;
    if (!tool_plan_make(name, &a, &plan)) {
        return (local_bots_call_t)-1;
    }
    if (body != NULL) {
        snprintf(body, cap, "%s", plan.body);
    }
    return local_bots_grokbot_call(plan.get, plan.path);
}

static void test_grokbot_routes(void)
{
    /* Which tools go to Grok Bot with grokbot_direct on. */
    const char *always[] = {"ask_bot", "list_bots", "set_default_bot", "bot_status", "remind_me", "get_briefing"};
    for (size_t i = 0; i < sizeof(always) / sizeof(always[0]); i++) {
        CHECK(local_bots_grokbot_tool(always[i], false));
        CHECK(local_bots_grokbot_tool(always[i], true));
    }
    /* Notes go to Grok Bot unless notes_local keeps them on Groky. */
    CHECK(local_bots_grokbot_tool("note", false));
    CHECK(local_bots_grokbot_tool("read_notes", false));
    CHECK(!local_bots_grokbot_tool("note", true));
    CHECK(!local_bots_grokbot_tool("read_notes", true));
    const char *never[] = {"set_output", "ask_grok_bot", "set_timer", "control_home", "show_dial", "get_time", ""};
    for (size_t i = 0; i < sizeof(never) / sizeof(never[0]); i++) {
        CHECK(!local_bots_grokbot_tool(never[i], false));
    }
    CHECK(!local_bots_grokbot_tool(NULL, false));

    /* The classifier agrees with tool_plan_make's paths. */
    char body[TOOL_PLAN_BODY_MAX];
    CHECK(plan_grokbot("note", "buy milk", NULL, body, sizeof(body)) == LOCAL_BOTS_CALL_NOTE);
    CHECK(strcmp(body, "{\"text\":\"buy milk\"}") == 0);
    CHECK(plan_grokbot("read_notes", NULL, NULL, NULL, 0) == LOCAL_BOTS_CALL_READ_NOTES);
    CHECK(plan_grokbot("remind_me", "call the vet", "in 10 minutes", body, sizeof(body)) == LOCAL_BOTS_CALL_REMIND);
    CHECK(strcmp(body, "{\"text\":\"call the vet\",\"when\":\"in 10 minutes\"}") == 0);
    CHECK(plan_grokbot("get_briefing", NULL, NULL, NULL, 0) == LOCAL_BOTS_CALL_BRIEFING);
    CHECK(plan_grokbot("set_output", NULL, NULL, NULL, 0) == (local_bots_call_t)-1);
    /* Named bots still classify as before. */
    CHECK(local_bots_grokbot_call(false, "/v1/bots/home/ask") == LOCAL_BOTS_CALL_ASK);
    CHECK(local_bots_grokbot_call(true, "/v1/bots") == LOCAL_BOTS_CALL_LIST);
    /* Wrong methods and near misses are not. */
    CHECK(local_bots_grokbot_call(true, "/v1/reminders") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_grokbot_call(false, "/v1/briefings/latest") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_grokbot_call(true, "/v1/notes/x") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_grokbot_call(true, "/v1/briefings") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_grokbot_call(false, "/v1/output") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_grokbot_call(true, NULL) == LOCAL_BOTS_CALL_NONE);
    /* local_bots_call itself is unchanged: notes are not named-bot calls. */
    CHECK(local_bots_call(true, "/v1/notes") == LOCAL_BOTS_CALL_NONE);
    CHECK(local_bots_call(false, "/v1/reminders") == LOCAL_BOTS_CALL_NONE);
    /* No "bot" field for these. */
    CHECK(local_bots_body_bot(LOCAL_BOTS_CALL_NOTE, "x") == NULL);
    CHECK(local_bots_body_bot(LOCAL_BOTS_CALL_REMIND, "x") == NULL);
}

static void test_ask_text(void)
{
    char out[256];
    local_bots_args_t a = {.text = "buy milk"};
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_NOTE, &a, out, sizeof(out)) > 0 &&
          strcmp(out, "Save this note: buy milk") == 0);
    local_bots_args_t blank = {.text = ""};
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_NOTE, &blank, out, sizeof(out)) == -1 && out[0] == '\0');
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_NOTE, NULL, out, sizeof(out)) == -1);
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_READ_NOTES, NULL, out, sizeof(out)) > 0 &&
          strcmp(out, "Read my saved notes back to me.") == 0);
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_BRIEFING, NULL, out, sizeof(out)) > 0 &&
          strcmp(out, "Give me my latest briefing.") == 0);
    local_bots_args_t rel = {.text = "call the vet", .when = "in 10 minutes"};
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_REMIND, &rel, out, sizeof(out)) > 0 &&
          strcmp(out, "Remind me in 10 minutes: call the vet") == 0);
    local_bots_args_t clock = {.text = "stretch", .when = "17:30"};
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_REMIND, &clock, out, sizeof(out)) > 0 &&
          strcmp(out, "Remind me at 17:30: stretch") == 0);
    local_bots_args_t iso = {.text = "stretch", .when = "2026-12-21T09:00"};
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_REMIND, &iso, out, sizeof(out)) > 0 &&
          strcmp(out, "Remind me at 2026-12-21T09:00: stretch") == 0);
    local_bots_args_t no_when = {.text = "stretch"};
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_REMIND, &no_when, out, sizeof(out)) == -1 && out[0] == '\0');
    local_bots_args_t no_text = {.when = "in 5 minutes"};
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_REMIND, &no_text, out, sizeof(out)) == -1);
    /* Named-bot calls give local_bots_question's text. */
    local_bots_args_t ask = {.bot = "Helper Bot", .request = "What is on my list?"};
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_ASK, &ask, out, sizeof(out)) > 0 &&
          strcmp(out, "What is on my list?") == 0);
    local_bots_args_t def = {.bot = "Helper Bot"};
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_DEFAULT, &def, out, sizeof(out)) > 0 &&
          strcmp(out, "Make Helper Bot my default bot from now on.") == 0);
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_NONE, &ask, out, sizeof(out)) == -1);
    /* Too small, and no room at all. */
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_NOTE, &a, out, 10) == -1 && out[0] == '\0');
    CHECK(local_bots_ask_text(LOCAL_BOTS_CALL_READ_NOTES, NULL, NULL, 10) == -1);
}

static void test_grokbot_shapes(void)
{
    /* The original remind_me tool, second sentence for Grok Bot. */
    CHECK(strcmp(LOCAL_REMIND_ME_TOOL.name, "remind_me") == 0);
    CHECK(strcmp(LOCAL_REMIND_ME_TOOL.description,
                 "Set a reminder. Call this at once without waiting to speak. The spoken confirmation arrives later.") == 0);
    CHECK(strcmp(LOCAL_REMIND_ME_TOOL.parameters,
                 "{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\",\"description\":\"What to "
                 "remind them about.\"},\"when\":{\"type\":\"string\",\"description\":\"When, as 'in 10 minutes', "
                 "'in 2 hours', '17:30', or an ISO-8601 time.\"}},\"required\":[\"text\",\"when\"]}") == 0);
    CHECK(strcmp(LOCAL_GET_BRIEFING_TOOL.name, "get_briefing") == 0);
    CHECK(strcmp(LOCAL_GET_BRIEFING_TOOL.description,
                 "Get the latest briefing a bot prepared, such as the morning briefing.") == 0);
    CHECK(strcmp(LOCAL_GET_BRIEFING_TOOL.parameters, "{\"type\":\"object\",\"properties\":{}}") == 0);
    /* The original Grok Bot notes sentence, word for word, then where they are kept. */
    const char *original = "\n- Use remind_me for reminders, note to save a note, read_notes to hear notes "
                           "back, and get_briefing for the latest briefing. Confirm in one short sentence.";
    CHECK(strncmp(LOCAL_GROKBOT_NOTES_RULE, original, strlen(original)) == 0);
    CHECK(strstr(LOCAL_GROKBOT_NOTES_RULE, "The answer arrives later.") != NULL);
    CHECK(strstr(LOCAL_GROKBOT_NOTES_RULE, "Grok Bot") == NULL);
    CHECK(strstr(LOCAL_GROKBOT_NOTES_RULE, LOCAL_GROKBOT_NOTES_RULE_MARK) != NULL);
    CHECK(strstr(original, LOCAL_GROKBOT_NOTES_RULE_MARK) != NULL);
    CHECK(strstr(original, LOCAL_GROKBOT_REMIND_RULE_MARK) != NULL);
    CHECK(strstr(LOCAL_GROKBOT_REMIND_RULE, LOCAL_GROKBOT_REMIND_RULE_MARK) != NULL);
    CHECK(strstr(LOCAL_GROKBOT_REMIND_RULE, "note") == NULL);
    /* The local notes rule (notes_local) has the Grok Bot notes mark, so with notes on
     * Groky the Grok Bot notes sentence is never added on top. */
    CHECK(strstr(LOCAL_NOTES_RULE, LOCAL_GROKBOT_NOTES_RULE_MARK) != NULL);
    CHECK(strstr(LOCAL_NOTES_RULE, LOCAL_GROKBOT_REMIND_RULE_MARK) == NULL);
}

static void test_grokbot_extras(void)
{
    local_bots_extras_t ex;
    fake_tools_t none = {{"ask_grok_bot", "get_time"}, 2};

    local_bots_grokbot_extras(false, fake_has, &none, "Be brief.", &ex);
    CHECK(ex.tool_count == 8);
    CHECK(ex.tools[0] == &LOCAL_ASK_BOT_TOOL && ex.tools[3] == &LOCAL_BOT_STATUS_TOOL);
    CHECK(ex.tools[4] == &LOCAL_REMIND_ME_TOOL && ex.tools[5] == &LOCAL_NOTE_TOOL &&
          ex.tools[6] == &LOCAL_READ_NOTES_TOOL && ex.tools[7] == &LOCAL_GET_BRIEFING_TOOL);
    CHECK(ex.rule_count == 3 && ex.rules[2] == LOCAL_GROKBOT_NOTES_RULE);

    /* On, notes_local on: the store keeps notes, so no note tools here (add_local_tools adds them). */
    local_bots_grokbot_extras(true, fake_has, &none, "Be brief.", &ex);
    CHECK(ex.tool_count == 6 && ex.tools[4] == &LOCAL_REMIND_ME_TOOL && ex.tools[5] == &LOCAL_GET_BRIEFING_TOOL);
    CHECK(ex.rule_count == 3 && ex.rules[2] == LOCAL_GROKBOT_REMIND_RULE);
    char ins[1024];
    snprintf(ins, sizeof(ins), "Be brief.%s", LOCAL_NOTES_RULE);
    local_bots_grokbot_extras(true, fake_has, &none, ins, &ex);
    CHECK(ex.rule_count == 3 && ex.rules[2] == LOCAL_GROKBOT_REMIND_RULE);

    /* A session that already has the Grok Bot notes tools and sentence: nothing twice. */
    fake_tools_t full = {{"ask_bot", "list_bots", "set_default_bot", "bot_status", "remind_me", "note",
                          "read_notes", "get_briefing"}, 8};
    snprintf(ins, sizeof(ins), "Be brief.%s%s\n- Use remind_me for reminders, note to save a note, read_notes to "
             "hear notes back, and get_briefing for the latest briefing.", LOCAL_BOTS_RULE, LOCAL_BOTS_STATUS_RULE);
    local_bots_grokbot_extras(false, fake_has, &full, ins, &ex);
    CHECK(ex.tool_count == 0 && ex.rule_count == 0);
    local_bots_grokbot_extras(true, fake_has, &full, ins, &ex);
    CHECK(ex.tool_count == 0 && ex.rule_count == 0);

    /* NULL has_tool / instructions: everything. */
    local_bots_grokbot_extras(false, NULL, NULL, NULL, &ex);
    CHECK(ex.tool_count == 8 && ex.rule_count == 3);
    local_bots_grokbot_extras(false, NULL, NULL, NULL, NULL);
}

int main(void)
{
    test_tools();
    test_classify();
    test_name();
    test_question();
    test_body_bot();
    test_add_bot();
    test_shapes();
    test_extras();
    test_grokbot_routes();
    test_ask_text();
    test_grokbot_shapes();
    test_grokbot_extras();
    if (failures != 0) {
        fprintf(stderr, "test_local_bots: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_local_bots: ok\n");
    return 0;
}
