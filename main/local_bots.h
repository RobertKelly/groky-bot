#pragma once

/* Local mode (docs/LOCAL_NOTES.md): named-bot voice tools straight to Grok Bot.
 *
 * Pure C, no ESP-IDF code; tested on the host by tests/test_local_bots.c.
 *
 * ask_bot, list_bots, set_default_bot and bot_status are sent to the stored
 * Grok Bot webhook like ask_grok_bot, with the usual webhook body plus the
 * bot name the model passed ("bot"). Grok Bot manages which bots exist and
 * answers through POST /v1/grokbot/callback, so Groky keeps no bot list.
 * When the post fails or the route is not ready, the call fails with "That
 * did not work". (The functions still take grokbot_direct; Groky always
 * passes true.)
 *
 * Session tools: the firmware's own xAI session has no named-bot tools.
 * local_bots_session_extras adds ask_bot, list_bots, set_default_bot and
 * bot_status, and the bots rules, unless the session already has them.
 * bot_status says its answer arrives later, like ask_bot, because it comes
 * through the callback.
 *
 * Section 12 of docs/LOCAL_NOTES.md: remind_me, get_briefing and, while
 * notes_local is off, note and read_notes are sent to Grok Bot the same
 * way, as plain questions without "bot" (local_bots_grokbot_tool /
 * local_bots_grokbot_call / local_bots_ask_text), and offered on every
 * session (local_bots_grokbot_extras). Groky stores no note or reminder
 * for them. */

#include <stdbool.h>
#include <stddef.h>

#include "local_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- which calls ------------------------------------------------------------ */

typedef enum {
    LOCAL_BOTS_CALL_NONE = 0, /* not a named-bot call */
    LOCAL_BOTS_CALL_ASK,      /* POST /v1/bots/{bot}/ask   (ask_bot) */
    LOCAL_BOTS_CALL_LIST,     /* GET  /v1/bots             (list_bots) */
    LOCAL_BOTS_CALL_DEFAULT,  /* POST /v1/bots/default     (set_default_bot) */
    LOCAL_BOTS_CALL_STATUS,   /* GET  /v1/bots/status[?bot=...] (bot_status) */
    /* Kept by Grok Bot (docs/LOCAL_NOTES.md section 5): */
    LOCAL_BOTS_CALL_NOTE,     /* POST /v1/notes            (note) */
    LOCAL_BOTS_CALL_READ_NOTES, /* GET /v1/notes           (read_notes) */
    LOCAL_BOTS_CALL_REMIND,   /* POST /v1/reminders        (remind_me) */
    LOCAL_BOTS_CALL_BRIEFING, /* GET  /v1/briefings/latest (get_briefing) */
} local_bots_call_t;

/* True for ask_bot, list_bots, set_default_bot and bot_status. */
bool local_bots_tool(const char *name);

/* Classifies the request tool_plan_make built for a tool call (method and
 * path) as a named-bot call. Anything else (notes, reminders, briefing,
 * output, unknown paths) is LOCAL_BOTS_CALL_NONE. */
local_bots_call_t local_bots_call(bool get, const char *path);

/* The tools sent to Grok Bot as asks.
 * The four named-bot tools, remind_me and get_briefing always; note and
 * read_notes only while notes_local is off (with notes_local on they stay
 * in the store on Groky). */
bool local_bots_grokbot_tool(const char *name, bool notes_local);

/* Like local_bots_call, plus the Grok Bot kept calls: POST /v1/notes,
 * GET /v1/notes, POST /v1/reminders and GET /v1/briefings/latest. Output and
 * unknown paths are LOCAL_BOTS_CALL_NONE. */
local_bots_call_t local_bots_grokbot_call(bool get, const char *path);

/* ---- what Grok Bot is sent ---------------------------------------------------- */

/* The bot name as the model passed it, with leading and trailing spaces and
 * tabs trimmed (no slug: Grok Bot matches names). False, out "", when
 * nothing is left or it does not fit. */
#define LOCAL_BOTS_NAME_MAX 96
bool local_bots_name(const char *raw, char *out, size_t cap);

/* The question text sent as "text":
 *   ask      the request, as given (bot and request needed)
 *   list     "Which bots can I ask?"
 *   status   "What did my bots say recently, and is anything waiting to be heard?"
 *            or, with a bot, "What did <bot> say recently, and is anything
 *            from it waiting to be heard?"
 *   default  "Make <bot> my default bot from now on." (bot needed)
 * bot and request may be NULL. Returns the length, or -1 (out "") when an
 * argument is missing, the call is NONE or out is too small. */
int local_bots_question(local_bots_call_t call, const char *bot, const char *request, char *out, size_t cap);

/* The arguments tool_plan_make put in the plan body, as the model passed
 * them. Any may be NULL. */
typedef struct {
    const char *bot;     /* ask_bot, set_default_bot, bot_status */
    const char *request; /* ask_bot */
    const char *text;    /* note, remind_me */
    const char *when;    /* remind_me */
} local_bots_args_t;

/* local_bots_question for every Grok Bot call, adding:
 *   note        "Save this note: <text>"                   (text needed)
 *   read_notes  "Read my saved notes back to me."
 *   remind      "Remind me <when>: <text>"                 (both needed; a
 *               when that starts with a digit, such as "17:30" or an
 *               ISO-8601 time, reads "Remind me at 17:30: <text>")
 *   briefing    "Give me my latest briefing."
 * Same return and failure rules. */
int local_bots_ask_text(local_bots_call_t call, const local_bots_args_t *args, char *out, size_t cap);

/* The "bot" field to send, or NULL for none: ask and default always carry
 * the bot, status only when one is named, list never. */
const char *local_bots_body_bot(local_bots_call_t call, const char *bot);

/* Adds ,"bot":<bot> (JSON-escaped) as the last member of the JSON object in
 * body, which holds len bytes and ends with '}' (the body
 * local_mode_grokbot_body builds). Returns the new length; -1 when body is
 * not an object, bot is empty or cap is too small (body is then unchanged). */
int local_bots_add_bot(char *body, size_t cap, int len, const char *bot);

/* ---- session.update extras ------------------------------------------------ */

extern const local_session_tool_t LOCAL_ASK_BOT_TOOL;
extern const local_session_tool_t LOCAL_LIST_BOTS_TOOL;
extern const local_session_tool_t LOCAL_SET_DEFAULT_BOT_TOOL;
extern const local_session_tool_t LOCAL_BOT_STATUS_TOOL;      /* answer later */

/* The bots rules; each is added only when its mark is not already in the
 * instructions. */
extern const char LOCAL_BOTS_RULE[];
extern const char LOCAL_BOTS_STATUS_RULE[];
extern const char LOCAL_BOTS_RULE_MARK[];
extern const char LOCAL_BOTS_STATUS_RULE_MARK[];

/* remind_me and get_briefing. remind_me says "Grok Bot keeps it.": Groky
 * has no reminder scheduler and Grok Bot holds the reminder. note and
 * read_notes reuse LOCAL_NOTE_TOOL / LOCAL_READ_NOTES_TOOL (local_settings.h). */
extern const local_session_tool_t LOCAL_REMIND_ME_TOOL;
extern const local_session_tool_t LOCAL_GET_BRIEFING_TOOL;

/* The Grok Bot notes rule plus a sentence saying Grok Bot keeps them, added
 * when notes_local is off; with notes_local on the notes rule comes from
 * local_session_extras and only the reminders / briefing rule is added. */
extern const char LOCAL_GROKBOT_NOTES_RULE[];
extern const char LOCAL_GROKBOT_REMIND_RULE[];
extern const char LOCAL_GROKBOT_NOTES_RULE_MARK[];   /* = LOCAL_NOTES_RULE_MARK */
extern const char LOCAL_GROKBOT_REMIND_RULE_MARK[];

#define LOCAL_BOTS_EXTRA_TOOLS_MAX 8
#define LOCAL_BOTS_EXTRA_RULES_MAX 3

typedef struct {
    const local_session_tool_t *tools[LOCAL_BOTS_EXTRA_TOOLS_MAX];
    size_t tool_count;
    const char *rules[LOCAL_BOTS_EXTRA_RULES_MAX];
    size_t rule_count;
} local_bots_extras_t;

/* has_tool(ctx, name) says whether the session already offers a tool by
 * that name. instructions may be NULL. With grokbot_direct off, nothing is
 * added. */
void local_bots_session_extras(bool (*has_tool)(void *ctx, const char *name), void *ctx,
                               const char *instructions, local_bots_extras_t *out);

/* local_bots_session_extras plus, while grokbot_direct is on,
 * remind_me and get_briefing, and note / read_notes when notes_local is
 * off, each unless already offered, and the matching Grok Bot notes rule unless its
 * mark is already in the instructions (the Grok Bot notes rule has both marks). With grokbot_direct off, nothing is added. */
void local_bots_grokbot_extras(bool notes_local, bool (*has_tool)(void *ctx, const char *name),
                               void *ctx, const char *instructions, local_bots_extras_t *out);

#ifdef __cplusplus
}
#endif
