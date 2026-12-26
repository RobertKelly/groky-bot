/* Host tests for main/local_settings.c: the note / read_notes tools and
 * rule sentence added to the session.update (docs/LOCAL_NOTES.md). */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "local_settings.h"
#include "tool_plan.h"

static int failures;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            fprintf(stderr, "%s:%d: FAIL %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                 \
        }                                                               \
    } while (0)

/* ---- session extras ---------------------------------------------------------- */

typedef struct {
    const char *names[8];
    size_t count;
} names_t;

static bool has_name(void *ctx, const char *name)
{
    const names_t *n = ctx;
    for (size_t i = 0; i < n->count; i++) {
        if (strcmp(n->names[i], name) == 0) {
            return true;
        }
    }
    return false;
}

static bool extras_have_tool(const local_session_extras_t *e, const char *name)
{
    for (size_t i = 0; i < e->tool_count; i++) {
        if (strcmp(e->tools[i]->name, name) == 0) {
            return true;
        }
    }
    return false;
}

static bool extras_have_rule(const local_session_extras_t *e, const char *rule)
{
    for (size_t i = 0; i < e->rule_count; i++) {
        if (e->rules[i] == rule) {
            return true;
        }
    }
    return false;
}

/* The original tool sentences, word for word. */
#define ORIGINAL_GROKBOT_NOTES_RULE                                                      \
    "\n- Use remind_me for reminders, note to save a note, read_notes to hear notes "  \
    "back, and get_briefing for the latest briefing. Confirm in one short sentence."

static void test_tool_shapes(void)
{
    /* Byte for byte the original note and read_notes tools
     * (compact JSON parameters, no spaces). */
    CHECK(strcmp(LOCAL_NOTE_TOOL.name, "note") == 0);
    CHECK(strcmp(LOCAL_NOTE_TOOL.description, "Save a short note the person dictates.") == 0);
    CHECK(strcmp(LOCAL_NOTE_TOOL.parameters,
                 "{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\",\"description\":"
                 "\"The note, as said.\"}},\"required\":[\"text\"]}") == 0);
    CHECK(strcmp(LOCAL_READ_NOTES_TOOL.name, "read_notes") == 0);
    CHECK(strcmp(LOCAL_READ_NOTES_TOOL.description, "Read back the person's saved notes.") == 0);
    CHECK(strcmp(LOCAL_READ_NOTES_TOOL.parameters, "{\"type\":\"object\",\"properties\":{}}") == 0);
    /* The rule. The notes rule does not offer remind_me or get_briefing. */
    CHECK(strstr(LOCAL_NOTES_RULE, "note to save a note") != NULL &&
          strstr(LOCAL_NOTES_RULE, "read_notes to hear notes back") != NULL &&
          strstr(LOCAL_NOTES_RULE, "Confirm in one short sentence.") != NULL);
    CHECK(strstr(LOCAL_NOTES_RULE, "remind_me") == NULL && strstr(LOCAL_NOTES_RULE, "get_briefing") == NULL);
    CHECK(strncmp(LOCAL_NOTES_RULE, "\n- ", 3) == 0);
    /* The mark is in the rule and in the original, so it is not added twice. */
    CHECK(strstr(LOCAL_NOTES_RULE, LOCAL_NOTES_RULE_MARK) != NULL &&
          strstr(ORIGINAL_GROKBOT_NOTES_RULE, LOCAL_NOTES_RULE_MARK));
    CHECK(strstr(LOCAL_NOTES_RULE, "set_output") == NULL && strstr(LOCAL_NOTES_RULE, "desk") == NULL);
    /* The tools route through the tool planner. */
    CHECK(tool_plan_lookup(LOCAL_NOTE_TOOL.name) == TOOL_PLAN_NOTE);
    CHECK(tool_plan_lookup(LOCAL_READ_NOTES_TOOL.name) == TOOL_PLAN_READ_NOTES);
    CHECK(tool_plan_lookup("set_output") == TOOL_PLAN_NONE);
}

static void test_session_extras(void)
{
    /* The firmware's own session.update (build_session_update). */
    names_t direct = {{"ask_grok_bot", "get_time", "set_volume", "set_voice", "list_voices", "set_timer",
                       "cancel_timer", "control_home"},
                      8};
    const char *ins = "You are Groky. Use ask_grok_bot for anything else.";
    local_session_extras_t e;

    /* notes_local off: nothing at all, whatever the session holds. */
    local_session_extras(false, has_name, &direct, ins, &e);
    CHECK(e.tool_count == 0 && e.rule_count == 0);
    local_session_extras(false, has_name, &direct, NULL, &e);
    CHECK(e.tool_count == 0 && e.rule_count == 0);
    local_session_extras(false, NULL, NULL, NULL, &e);
    CHECK(e.tool_count == 0 && e.rule_count == 0);

    /* notes_local on, direct session: note + read_notes and the notes rule. */
    local_session_extras(true, has_name, &direct, ins, &e);
    CHECK(e.tool_count == 2 && e.tools[0] == &LOCAL_NOTE_TOOL && e.tools[1] == &LOCAL_READ_NOTES_TOOL);
    CHECK(e.rule_count == 1 && e.rules[0] == LOCAL_NOTES_RULE);
    CHECK(!extras_have_tool(&e, "set_output") && !extras_have_tool(&e, "remind_me") &&
          !extras_have_tool(&e, "get_briefing"));

    /* No instructions or no has_tool: still well defined. */
    local_session_extras(true, NULL, NULL, NULL, &e);
    CHECK(e.tool_count == 2 && e.rule_count == 1 && !extras_have_tool(&e, "set_output"));

    /* A session that already has the tools and the original sentence. */
    names_t full = {{"ask_grok_bot", "get_time", "remind_me", "note", "read_notes", "get_briefing"}, 6};
    char full_ins[512];
    snprintf(full_ins, sizeof(full_ins), "You are Groky.%s Time now: 12:00.", ORIGINAL_GROKBOT_NOTES_RULE);
    local_session_extras(true, has_name, &full, full_ins, &e);
    CHECK(e.tool_count == 0 && e.rule_count == 0);

    /* The same tools with custom instructions: tools there, sentence not. */
    local_session_extras(true, has_name, &full, "Custom.", &e);
    CHECK(e.tool_count == 0 && e.rule_count == 1 && extras_have_rule(&e, LOCAL_NOTES_RULE));

    /* Only one of the two note tools present: only the other is added. */
    names_t half = {{"note"}, 1};
    local_session_extras(true, has_name, &half, ins, &e);
    CHECK(e.tool_count == 1 && e.tools[0] == &LOCAL_READ_NOTES_TOOL);

    /* Tuning twice (our own sentence already in): nothing more. */
    char once[512];
    snprintf(once, sizeof(once), "%s%s", ins, LOCAL_NOTES_RULE);
    names_t tuned = {{"note", "read_notes"}, 2};
    local_session_extras(true, has_name, &tuned, once, &e);
    CHECK(e.tool_count == 0 && e.rule_count == 0);

    local_session_extras(true, has_name, &direct, ins, NULL); /* no crash */
}

/* ---- failed answers made on Groky ------------------------------------------ */

static void test_failure_line(void)
{
    /* A local note call refused with 400 (blank text): the neutral line,
     * which names no other service. */
    const char *line = local_tool_failure_line(true, 400);
    CHECK(line != NULL && strcmp(line, "That did not work. Say that briefly.") == 0);
    CHECK(line != NULL && strstr(line, "relay") == NULL && strstr(line, "Relay") == NULL);
    CHECK(local_tool_failure_line(true, 500) == line);
    CHECK(local_tool_failure_line(true, 0) == line);
    CHECK(local_tool_failure_line(true, 199) == line);
    CHECK(local_tool_failure_line(true, 300) == line);
    /* Local successes keep groky_alerts_tool_result's output. */
    CHECK(local_tool_failure_line(true, 200) == NULL);
    CHECK(local_tool_failure_line(true, 201) == NULL);
    CHECK(local_tool_failure_line(true, 299) == NULL);
    /* Answers not made on Groky are never touched. */
    CHECK(local_tool_failure_line(false, 400) == NULL);
    CHECK(local_tool_failure_line(false, 500) == NULL);
    CHECK(local_tool_failure_line(false, 0) == NULL);
    CHECK(local_tool_failure_line(false, 200) == NULL);
}

int main(void)
{
    test_tool_shapes();
    test_session_extras();
    test_failure_line();
    if (failures != 0) {
        fprintf(stderr, "test_local_settings: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_local_settings: ok\n");
    return 0;
}
