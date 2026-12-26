#pragma once

/* Local mode (docs/LOCAL_NOTES.md): the note tools the session.update
 * offers, and the line for a failed answer made on Groky.
 *
 * Pure C, no ESP-IDF code; tested on the host by tests/test_local_settings.c.
 *
 * Session tools: the firmware's own session.update has no note or
 * read_notes. tune_session_json adds them while notes_local is on, and a
 * rule sentence, unless they are already there. */

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- failed answers made on Groky ----------------------------------------- */

/* For a failed answer made on Groky (every answer is) the model hears
 * this neutral line instead of groky_alerts_tool_result's. */
#define LOCAL_TOOL_FAILED_LINE "That did not work. Say that briefly."

/* The line that replaces groky_alerts_tool_result's output, or NULL to keep
 * it: NULL when answered_on_groky is false (Groky always passes true) and
 * for any 2xx answer. */
const char *local_tool_failure_line(bool answered_on_groky, int status);

/* ---- session.update extras ------------------------------------------------ */

typedef struct {
    const char *name;
    const char *description;
    const char *parameters; /* JSON object */
} local_session_tool_t;

extern const local_session_tool_t LOCAL_NOTE_TOOL;
extern const local_session_tool_t LOCAL_READ_NOTES_TOOL;

/* Appended to the instructions. The notes rule leaves out remind_me and
 * get_briefing (Grok Bot keeps those, local_bots.h). Each rule is added
 * only when the text below (LOCAL_*_RULE_MARK) is not already in the
 * instructions. */
extern const char LOCAL_NOTES_RULE[];
extern const char LOCAL_NOTES_RULE_MARK[];

#define LOCAL_SESSION_EXTRA_TOOLS_MAX 2
#define LOCAL_SESSION_EXTRA_RULES_MAX 1

typedef struct {
    const local_session_tool_t *tools[LOCAL_SESSION_EXTRA_TOOLS_MAX];
    size_t tool_count;
    const char *rules[LOCAL_SESSION_EXTRA_RULES_MAX];
    size_t rule_count;
} local_session_extras_t;

/* has_tool(ctx, name) says whether the session already offers a tool by
 * that name. instructions may be NULL. With notes_local off, nothing is
 * added. */
void local_session_extras(bool notes_local, bool (*has_tool)(void *ctx, const char *name), void *ctx,
                          const char *instructions, local_session_extras_t *out);

#ifdef __cplusplus
}
#endif
