#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Plans for the bot, notes, reminder and briefing voice tools.
 * Pure C, host tested: maps a function call to a request (method, path and
 * JSON body). The path is an internal key that names the call: nothing is
 * sent to it. voice_client's tool worker (never the LVGL task) hands the
 * plan to Grok Bot (local_bots.c) or the notes store (local_notes.c).
 *
 *   ask_bot {bot, request}   POST /v1/bots/{bot}/ask   {"request": ...}
 *   list_bots {}             GET  /v1/bots
 *   set_default_bot {bot}    POST /v1/bots/default     {"bot": ...}
 *   bot_status {bot?}        GET  /v1/bots/status[?bot=...]
 *   remind_me {text, when}   POST /v1/reminders        {"text": ..., "when": ...}
 *   note {text}              POST /v1/notes            {"text": ...}
 *   read_notes {}            GET  /v1/notes
 *   get_briefing {}          GET  /v1/briefings/latest
 */

#define TOOL_PLAN_PATH_MAX 80
#define TOOL_PLAN_BODY_MAX 1400
#define TOOL_BOT_ID_MAX 32

typedef enum {
    TOOL_PLAN_NONE = 0,
    TOOL_PLAN_ASK_BOT,
    TOOL_PLAN_LIST_BOTS,
    TOOL_PLAN_SET_DEFAULT_BOT,
    TOOL_PLAN_BOT_STATUS,
    TOOL_PLAN_REMIND_ME,
    TOOL_PLAN_NOTE,
    TOOL_PLAN_READ_NOTES,
    TOOL_PLAN_GET_BRIEFING,
} tool_kind_t;

typedef struct {
    const char *bot;
    const char *request;
    const char *text;
    const char *when;
} tool_args_t;

typedef struct {
    tool_kind_t tool;
    bool get;           /* GET, else POST with body */
    bool ask;           /* an ask: the answer is spoken later, like ask_grok_bot */
    char path[TOOL_PLAN_PATH_MAX];
    char body[TOOL_PLAN_BODY_MAX];
    const char *error;  /* when planning fails: a short JSON error for the model */
} tool_plan_t;

tool_kind_t tool_plan_lookup(const char *name);
/* False for an unknown tool (error NULL) or bad arguments (error set). */
bool tool_plan_make(const char *name, const tool_args_t *args, tool_plan_t *out);

/* JSON string body escaping. Returns the length, or -1 if cap is short. */
int tool_json_escape(const char *in, char *out, size_t cap);
/* Bot ids go into a URL path: [A-Za-z0-9_.-], 1..32 chars, not "." / "..". */
bool tool_bot_id_ok(const char *id);
/* Spoken bot name -> bot slug: trim, lowercase, spaces/tabs/underscores
 * to single hyphens. False (and out "") when nothing is left or out is short. */
bool tool_bot_slug(const char *in, char *out, size_t cap);
