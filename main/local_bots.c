#include "local_bots.h"

#include <stdio.h>
#include <string.h>

#include "local_settings.h"
#include "tool_plan.h"

/* ---- which calls ------------------------------------------------------------ */

bool local_bots_tool(const char *name)
{
    switch (tool_plan_lookup(name)) {
    case TOOL_PLAN_ASK_BOT:
    case TOOL_PLAN_LIST_BOTS:
    case TOOL_PLAN_SET_DEFAULT_BOT:
    case TOOL_PLAN_BOT_STATUS:
        return true;
    default:
        return false;
    }
}

#define BOTS_PREFIX "/v1/bots/"

local_bots_call_t local_bots_call(bool get, const char *path)
{
    if (path == NULL) {
        return LOCAL_BOTS_CALL_NONE;
    }
    if (get) {
        if (strcmp(path, "/v1/bots") == 0) {
            return LOCAL_BOTS_CALL_LIST;
        }
        if (strcmp(path, "/v1/bots/status") == 0 || strncmp(path, "/v1/bots/status?bot=", 20) == 0) {
            return LOCAL_BOTS_CALL_STATUS;
        }
        return LOCAL_BOTS_CALL_NONE;
    }
    if (strcmp(path, "/v1/bots/default") == 0) {
        return LOCAL_BOTS_CALL_DEFAULT;
    }
    /* /v1/bots/{bot}/ask with one non-empty path segment for the bot. */
    size_t plen = strlen(BOTS_PREFIX);
    size_t n = strlen(path);
    if (strncmp(path, BOTS_PREFIX, plen) == 0 && n > plen + 4 && strcmp(path + n - 4, "/ask") == 0) {
        const char *seg = path + plen;
        const char *slash = strchr(seg, '/');
        if (slash == path + n - 4 && slash > seg) {
            return LOCAL_BOTS_CALL_ASK;
        }
    }
    return LOCAL_BOTS_CALL_NONE;
}

bool local_bots_grokbot_tool(const char *name, bool notes_local)
{
    switch (tool_plan_lookup(name)) {
    case TOOL_PLAN_ASK_BOT:
    case TOOL_PLAN_LIST_BOTS:
    case TOOL_PLAN_SET_DEFAULT_BOT:
    case TOOL_PLAN_BOT_STATUS:
    case TOOL_PLAN_REMIND_ME:
    case TOOL_PLAN_GET_BRIEFING:
        return true;
    case TOOL_PLAN_NOTE:
    case TOOL_PLAN_READ_NOTES:
        return !notes_local;
    default:
        return false;
    }
}

local_bots_call_t local_bots_grokbot_call(bool get, const char *path)
{
    local_bots_call_t call = local_bots_call(get, path);
    if (call != LOCAL_BOTS_CALL_NONE || path == NULL) {
        return call;
    }
    if (strcmp(path, "/v1/notes") == 0) {
        return get ? LOCAL_BOTS_CALL_READ_NOTES : LOCAL_BOTS_CALL_NOTE;
    }
    if (!get && strcmp(path, "/v1/reminders") == 0) {
        return LOCAL_BOTS_CALL_REMIND;
    }
    if (get && strcmp(path, "/v1/briefings/latest") == 0) {
        return LOCAL_BOTS_CALL_BRIEFING;
    }
    return LOCAL_BOTS_CALL_NONE;
}

/* ---- what Grok Bot is sent ---------------------------------------------------- */

static bool blank(char c)
{
    return c == ' ' || c == '\t';
}

bool local_bots_name(const char *raw, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return false;
    }
    out[0] = '\0';
    if (raw == NULL) {
        return false;
    }
    while (blank(*raw)) {
        raw++;
    }
    size_t n = strlen(raw);
    while (n > 0 && blank(raw[n - 1])) {
        n--;
    }
    if (n == 0 || n >= cap) {
        return false;
    }
    memcpy(out, raw, n);
    out[n] = '\0';
    return true;
}

static bool present(const char *s)
{
    return s != NULL && s[0] != '\0';
}

int local_bots_question(local_bots_call_t call, const char *bot, const char *request, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    int n = -1;
    switch (call) {
    case LOCAL_BOTS_CALL_ASK:
        if (present(bot) && present(request)) {
            n = snprintf(out, cap, "%s", request);
        }
        break;
    case LOCAL_BOTS_CALL_LIST:
        n = snprintf(out, cap, "Which bots can I ask?");
        break;
    case LOCAL_BOTS_CALL_STATUS:
        if (present(bot)) {
            n = snprintf(out, cap, "What did %s say recently, and is anything from it waiting to be heard?", bot);
        } else {
            n = snprintf(out, cap, "What did my bots say recently, and is anything waiting to be heard?");
        }
        break;
    case LOCAL_BOTS_CALL_DEFAULT:
        if (present(bot)) {
            n = snprintf(out, cap, "Make %s my default bot from now on.", bot);
        }
        break;
    default:
        break;
    }
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

int local_bots_ask_text(local_bots_call_t call, const local_bots_args_t *args, char *out, size_t cap)
{
    static const local_bots_args_t none = {0};
    const local_bots_args_t *a = args != NULL ? args : &none;
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    int n = -1;
    switch (call) {
    case LOCAL_BOTS_CALL_NOTE:
        if (present(a->text)) {
            n = snprintf(out, cap, "Save this note: %s", a->text);
        }
        break;
    case LOCAL_BOTS_CALL_READ_NOTES:
        n = snprintf(out, cap, "Read my saved notes back to me.");
        break;
    case LOCAL_BOTS_CALL_REMIND:
        if (present(a->text) && present(a->when)) {
            const char *at = a->when[0] >= '0' && a->when[0] <= '9' ? "at " : "";
            n = snprintf(out, cap, "Remind me %s%s: %s", at, a->when, a->text);
        }
        break;
    case LOCAL_BOTS_CALL_BRIEFING:
        n = snprintf(out, cap, "Give me my latest briefing.");
        break;
    default:
        return local_bots_question(call, a->bot, a->request, out, cap);
    }
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

const char *local_bots_body_bot(local_bots_call_t call, const char *bot)
{
    switch (call) {
    case LOCAL_BOTS_CALL_ASK:
    case LOCAL_BOTS_CALL_DEFAULT:
    case LOCAL_BOTS_CALL_STATUS:
        return present(bot) ? bot : NULL;
    default:
        return NULL;
    }
}

int local_bots_add_bot(char *body, size_t cap, int len, const char *bot)
{
    static const char key[] = ",\"bot\":\"";
    if (body == NULL || len < 2 || (size_t)len >= cap || body[0] != '{' || body[len - 1] != '}' ||
        !present(bot)) {
        return -1;
    }
    /* Escape into the room after the object, then move it into place. */
    size_t at = (size_t)len - 1; /* where '}' is */
    size_t klen = sizeof(key) - 1;
    if (at + klen >= cap) {
        return -1;
    }
    int w = tool_json_escape(bot, body + at + klen, cap - at - klen);
    if (w < 0 || at + klen + (size_t)w + 2 >= cap) {
        body[at] = '}';
        body[at + 1] = '\0';
        return -1;
    }
    memcpy(body + at, key, klen);
    size_t n = at + klen + (size_t)w;
    body[n++] = '"';
    body[n++] = '}';
    body[n] = '\0';
    return (int)n;
}

/* ---- session.update extras ------------------------------------------------ */

/* Key order as session tools are sent. */
const local_session_tool_t LOCAL_ASK_BOT_TOOL = {
    "ask_bot",
    "Ask one of the person's other bots by name, for example when they say "
    "'ask the home bot' or 'check with the calendar bot'. Only for questions meant for that bot, "
    "never for general or public questions. Call this at once without waiting to speak. "
    "The spoken answer arrives later.",
    "{\"type\":\"object\",\"properties\":{\"bot\":{\"type\":\"string\","
    "\"description\":\"The bot to ask, by id or name, from list_bots.\"},"
    "\"request\":{\"type\":\"string\",\"description\":\"What to ask that bot, in one sentence.\"}},"
    "\"required\":[\"bot\",\"request\"]}",
};

const local_session_tool_t LOCAL_LIST_BOTS_TOOL = {
    "list_bots",
    "List the bots the person can ask by name.",
    "{\"type\":\"object\",\"properties\":{}}",
};

const local_session_tool_t LOCAL_SET_DEFAULT_BOT_TOOL = {
    "set_default_bot",
    "Make one of the person's bots the default, so questions that do not "
    "name a bot go to it. Use it when they say 'use the research bot from now on'.",
    "{\"type\":\"object\",\"properties\":{\"bot\":{\"type\":\"string\","
    "\"description\":\"The bot id or name, from list_bots.\"}},\"required\":[\"bot\"]}",
};

/* The answer comes later through the Grok Bot callback, so the
 * description ends like ask_bot's. */
const local_session_tool_t LOCAL_BOT_STATUS_TOOL = {
    "bot_status",
    "Get what the person's bots said recently and what is waiting to be heard. "
    "Use it for 'what did I miss' or 'anything from the home bot'. Call this at once without waiting to speak. "
    "The spoken answer arrives later.",
    "{\"type\":\"object\",\"properties\":{\"bot\":{\"type\":\"string\","
    "\"description\":\"Optional bot id or name. Leave it out for all bots.\"}}}",
};

const char LOCAL_BOTS_RULE[] =
    "\n- Use ask_bot when the person names another bot, for example 'ask the "
    "home bot', and the question is for that bot. Use list_bots when they ask which bots they have. "
    "Do not send general or public questions through these tools. Speak as yourself.";
const char LOCAL_BOTS_STATUS_RULE[] =
    "\n- Use set_default_bot when the person picks a bot to use from now on. "
    "Use bot_status when they ask what they missed or what a bot said.";
const char LOCAL_BOTS_RULE_MARK[] = "Use ask_bot when the person names another bot";
const char LOCAL_BOTS_STATUS_RULE_MARK[] = "Use set_default_bot when the person picks a bot";

void local_bots_session_extras(bool (*has_tool)(void *ctx, const char *name), void *ctx,
                               const char *instructions, local_bots_extras_t *out)
{
    static const local_session_tool_t *const tools[] = {
        &LOCAL_ASK_BOT_TOOL, &LOCAL_LIST_BOTS_TOOL, &LOCAL_SET_DEFAULT_BOT_TOOL, &LOCAL_BOT_STATUS_TOOL,
    };
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    for (size_t i = 0; i < sizeof(tools) / sizeof(tools[0]); i++) {
        if ((has_tool == NULL || !has_tool(ctx, tools[i]->name)) && out->tool_count < LOCAL_BOTS_EXTRA_TOOLS_MAX) {
            out->tools[out->tool_count++] = tools[i];
        }
    }
    if (instructions == NULL || strstr(instructions, LOCAL_BOTS_RULE_MARK) == NULL) {
        out->rules[out->rule_count++] = LOCAL_BOTS_RULE;
    }
    if (instructions == NULL || strstr(instructions, LOCAL_BOTS_STATUS_RULE_MARK) == NULL) {
        out->rules[out->rule_count++] = LOCAL_BOTS_STATUS_RULE;
    }
}

/* ---- reminders, briefings and notes kept by Grok Bot ------------------------ */

/* Its second sentence is for Grok Bot (Groky has no reminder scheduler). */
const local_session_tool_t LOCAL_REMIND_ME_TOOL = {
    "remind_me",
    "Set a reminder. Call this at once without waiting to speak. The spoken confirmation arrives later.",
    "{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\","
    "\"description\":\"What to remind them about.\"},\"when\":{\"type\":\"string\","
    "\"description\":\"When, as 'in 10 minutes', 'in 2 hours', '17:30', or an ISO-8601 time.\"}},"
    "\"required\":[\"text\",\"when\"]}",
};

const local_session_tool_t LOCAL_GET_BRIEFING_TOOL = {
    "get_briefing",
    "Get the latest briefing a bot prepared, such as the morning briefing.",
    "{\"type\":\"object\",\"properties\":{}}",
};

/* The Grok Bot notes rule, plus where these are kept. */
const char LOCAL_GROKBOT_NOTES_RULE[] =
    "\n- Use remind_me for reminders, note to save a note, read_notes to hear notes "
    "back, and get_briefing for the latest briefing. Confirm in one short sentence. "
    "The answer arrives later.";
const char LOCAL_GROKBOT_REMIND_RULE[] =
    "\n- Use remind_me for reminders and get_briefing for the latest briefing. "
    "The answer arrives later.";
const char LOCAL_GROKBOT_NOTES_RULE_MARK[] = "read_notes to hear notes back";
const char LOCAL_GROKBOT_REMIND_RULE_MARK[] = "Use remind_me for reminders";

static void extra_tool(bool (*has_tool)(void *, const char *), void *ctx, const local_session_tool_t *tool,
                       local_bots_extras_t *out)
{
    if ((has_tool == NULL || !has_tool(ctx, tool->name)) && out->tool_count < LOCAL_BOTS_EXTRA_TOOLS_MAX) {
        out->tools[out->tool_count++] = tool;
    }
}

void local_bots_grokbot_extras(bool notes_local, bool (*has_tool)(void *ctx, const char *name),
                               void *ctx, const char *instructions, local_bots_extras_t *out)
{
    if (out == NULL) {
        return;
    }
    local_bots_session_extras(has_tool, ctx, instructions, out);
    extra_tool(has_tool, ctx, &LOCAL_REMIND_ME_TOOL, out);
    if (!notes_local) {
        extra_tool(has_tool, ctx, &LOCAL_NOTE_TOOL, out);
        extra_tool(has_tool, ctx, &LOCAL_READ_NOTES_TOOL, out);
    }
    extra_tool(has_tool, ctx, &LOCAL_GET_BRIEFING_TOOL, out);
    const char *rule = notes_local ? LOCAL_GROKBOT_REMIND_RULE : LOCAL_GROKBOT_NOTES_RULE;
    const char *mark = notes_local ? LOCAL_GROKBOT_REMIND_RULE_MARK : LOCAL_GROKBOT_NOTES_RULE_MARK;
    if ((instructions == NULL || strstr(instructions, mark) == NULL) && out->rule_count < LOCAL_BOTS_EXTRA_RULES_MAX) {
        out->rules[out->rule_count++] = rule;
    }
}
