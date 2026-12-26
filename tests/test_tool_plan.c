/* Planned voice tools: each function call becomes the right
 * method, internal path key and escaped JSON body; bad arguments are
 * refused before any job runs.
 * gcc -Wall -Werror -Wextra -I main tests/test_tool_plan.c main/tool_plan.c */
#include "tool_plan.h"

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

static tool_plan_t g_plan;

static int plan(const char *name, tool_args_t args)
{
    return tool_plan_make(name, &args, &g_plan);
}

static int is(int get, const char *path, const char *body)
{
    return g_plan.get == get && strcmp(g_plan.path, path) == 0 && strcmp(g_plan.body, body) == 0;
}

static void test_routes(void)
{
    expect("ask_bot", plan("ask_bot", (tool_args_t){.bot = "research", .request = "what is new"}) &&
                          is(0, "/v1/bots/research/ask", "{\"request\":\"what is new\"}") && g_plan.ask);
    expect("list_bots", plan("list_bots", (tool_args_t){0}) && is(1, "/v1/bots", ""));
    expect("set_default_bot", plan("set_default_bot", (tool_args_t){.bot = "home"}) &&
                                  is(0, "/v1/bots/default", "{\"bot\":\"home\"}") && !g_plan.ask);
    expect("bot_status for all", plan("bot_status", (tool_args_t){0}) && is(1, "/v1/bots/status", ""));
    expect("bot_status for one", plan("bot_status", (tool_args_t){.bot = "briefing"}) &&
                                     is(1, "/v1/bots/status?bot=briefing", ""));
    expect("remind_me", plan("remind_me", (tool_args_t){.text = "water plants", .when = "in 2 hours"}) &&
                            is(0, "/v1/reminders", "{\"text\":\"water plants\",\"when\":\"in 2 hours\"}"));
    expect("note", plan("note", (tool_args_t){.text = "buy milk"}) && is(0, "/v1/notes", "{\"text\":\"buy milk\"}"));
    expect("read_notes", plan("read_notes", (tool_args_t){0}) && is(1, "/v1/notes", ""));
    expect("get_briefing", plan("get_briefing", (tool_args_t){0}) && is(1, "/v1/briefings/latest", ""));
    expect("set_output is not a planned tool", !plan("set_output", (tool_args_t){0}) && g_plan.error == NULL &&
                                                   tool_plan_lookup("set_output") == TOOL_PLAN_NONE);
    expect("other tools are not ours", !plan("get_time", (tool_args_t){0}) && g_plan.error == NULL &&
                                           tool_plan_lookup("ask_grok_bot") == TOOL_PLAN_NONE);
}

static void test_bad_args(void)
{
    expect("ask_bot needs a bot", !plan("ask_bot", (tool_args_t){.request = "x"}) && g_plan.error != NULL);
    expect("ask_bot needs a request", !plan("ask_bot", (tool_args_t){.bot = "home"}) && g_plan.error != NULL);
    expect("bot ids cannot walk the path", !plan("ask_bot", (tool_args_t){.bot = "../admin", .request = "x"}) &&
                                               !plan("bot_status", (tool_args_t){.bot = "a/b"}) &&
                                               !plan("set_default_bot", (tool_args_t){.bot = ".."}));
    expect("bot id length is bounded", !tool_bot_id_ok("abcdefghijklmnopqrstuvwxyz0123456789") && tool_bot_id_ok("home"));
    expect("remind_me needs text and when", !plan("remind_me", (tool_args_t){.text = "x"}) && g_plan.error != NULL);
}

static void test_escape(void)
{
    char out[64];
    expect("quotes, backslash, newline and control escaped",
           tool_json_escape("a\"b\\c\nd\x01", out, sizeof(out)) > 0 && strcmp(out, "a\\\"b\\\\c\\nd\\u0001") == 0);
    expect("short buffer reports -1", tool_json_escape("hello", out, 4) == -1 && out[0] == '\0');
    expect("note body is escaped", plan("note", (tool_args_t){.text = "say \"hi\""}) &&
                                       strcmp(g_plan.body, "{\"text\":\"say \\\"hi\\\"\"}") == 0);
    static char big[TOOL_PLAN_BODY_MAX + 10];
    memset(big, 'x', sizeof(big) - 1);
    expect("an over-long note is refused, not truncated",
           !plan("note", (tool_args_t){.text = big}) && g_plan.error != NULL);
}

static void test_spoken_names(void)
{
    char out[TOOL_BOT_ID_MAX + 1];
    expect("slug trims, lowercases and joins words with hyphens",
           tool_bot_slug("  Kitchen Lights ", out, sizeof(out)) && strcmp(out, "kitchen-lights") == 0);
    expect("slug turns underscores and runs of spaces into one hyphen",
           tool_bot_slug("Morning_Briefing   Weekly\tPlanning", out, sizeof(out)) &&
               strcmp(out, "morning-briefing-weekly-planning") == 0);
    expect("slug of only spaces is empty", !tool_bot_slug("   ", out, sizeof(out)) && out[0] == '\0');
    expect("slug refuses a result that does not fit", !tool_bot_slug("abcdefghijklmnopqrstuvwxyz0123456789", out, sizeof(out)));
    expect("slug leaves unsafe characters for the id check to reject",
           tool_bot_slug("../Admin", out, sizeof(out)) && strcmp(out, "../admin") == 0 && !tool_bot_id_ok(out));

    expect("ask_bot accepts a spoken name with spaces",
           plan("ask_bot", (tool_args_t){.bot = "Kitchen Lights", .request = "lights?"}) &&
               is(0, "/v1/bots/kitchen-lights/ask", "{\"request\":\"lights?\"}"));
    expect("ask_bot accepts a long spoken label",
           plan("ask_bot", (tool_args_t){.bot = "Morning Briefing Weekly Planning", .request = "today"}) &&
               is(0, "/v1/bots/morning-briefing-weekly-planning/ask", "{\"request\":\"today\"}"));
    expect("bot_status accepts a spoken name",
           plan("bot_status", (tool_args_t){.bot = "Notes Bot"}) &&
               is(1, "/v1/bots/status?bot=notes-bot", ""));
    expect("set_default_bot sends the slug",
           plan("set_default_bot", (tool_args_t){.bot = "Weekly Team Planning Meeting"}) &&
               is(0, "/v1/bots/default", "{\"bot\":\"weekly-team-planning-meeting\"}"));
    expect("a spoken name cannot walk the path",
           !plan("ask_bot", (tool_args_t){.bot = ".. / admin", .request = "x"}) &&
               !plan("ask_bot", (tool_args_t){.bot = "a/b bot", .request = "x"}));
    expect("plain ids are unchanged",
           plan("ask_bot", (tool_args_t){.bot = "research", .request = "x"}) &&
               is(0, "/v1/bots/research/ask", "{\"request\":\"x\"}"));
}

int main(void)
{
    test_routes();
    test_bad_args();
    test_escape();
    test_spoken_names();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("tool plan ok\n");
    return 0;
}
