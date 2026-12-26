#include "local_settings.h"

#include <string.h>

/* ---- failed answers made on Groky ----------------------------------------- */

const char *local_tool_failure_line(bool answered_on_groky, int status)
{
    if (!answered_on_groky || (status >= 200 && status < 300)) {
        return NULL;
    }
    return LOCAL_TOOL_FAILED_LINE;
}

/* ---- session.update extras ------------------------------------------------ */

/* Key order as session tools are sent. */
const local_session_tool_t LOCAL_NOTE_TOOL = {
    "note",
    "Save a short note the person dictates.",
    "{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\",\"description\":\"The note, as said.\"}},"
    "\"required\":[\"text\"]}",
};

const local_session_tool_t LOCAL_READ_NOTES_TOOL = {
    "read_notes",
    "Read back the person's saved notes.",
    "{\"type\":\"object\",\"properties\":{}}",
};

const char LOCAL_NOTES_RULE[] =
    "\n- Use note to save a note and read_notes to hear notes back. Confirm in one short sentence.";
const char LOCAL_NOTES_RULE_MARK[] = "read_notes to hear notes back";

static void add_tool(bool (*has_tool)(void *, const char *), void *ctx, const local_session_tool_t *tool,
                     local_session_extras_t *out)
{
    if (has_tool != NULL && has_tool(ctx, tool->name)) {
        return;
    }
    if (out->tool_count < LOCAL_SESSION_EXTRA_TOOLS_MAX) {
        out->tools[out->tool_count++] = tool;
    }
}

static void add_rule(const char *instructions, const char *mark, const char *rule, local_session_extras_t *out)
{
    if (instructions != NULL && strstr(instructions, mark) != NULL) {
        return;
    }
    if (out->rule_count < LOCAL_SESSION_EXTRA_RULES_MAX) {
        out->rules[out->rule_count++] = rule;
    }
}

void local_session_extras(bool notes_local, bool (*has_tool)(void *ctx, const char *name), void *ctx,
                          const char *instructions, local_session_extras_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (notes_local) {
        add_tool(has_tool, ctx, &LOCAL_NOTE_TOOL, out);
        add_tool(has_tool, ctx, &LOCAL_READ_NOTES_TOOL, out);
        add_rule(instructions, LOCAL_NOTES_RULE_MARK, LOCAL_NOTES_RULE, out);
    }
}
