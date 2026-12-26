#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"

#include "tool_plan.h"

/* Named-bot looks, persisted timers and saved weekday alarms. Pure rules
 * live in bot_style.c, alarm_store.c and tool_plan.c; this file is the glue.
 *
 * Nothing here draws words. NVS writes run on the small "groky_alerts"
 * worker; sounds go through earcon_post(). The LVGL task only calls the
 * tick and the gesture hooks, which take a spinlock for a few hundred
 * bytes at most. */

/* From face_ux_start(): NVS alarm blob and worker task. */
void groky_alerts_start(void);

/* ---- any task --------------------------------------------------------- */

/* speak / answer (WS or HTTP /speak) with optional "color" and "shape":
 * the bot's look for that reply. Absent fields change nothing. */
void groky_alerts_bot_look_json(const cJSON *root);

/* ---- voice tools (voice_client.c) -------------------------------------- */

/* Plan a bot, notes, reminder or briefing tool call (heap plan,
 * freed by the caller). NULL for tools this file does not own;
 * *error is set when the arguments were bad. */
tool_plan_t *groky_alerts_tool_plan(const char *name, const cJSON *args, const char **error);
/* After the call on the tool worker: the text for function_call_output
 * (the answer's "function_call_output", else the 2xx body, else "That did
 * not work. Say that briefly."). path and get name the call (unused). */
void groky_alerts_tool_result(const char *path, bool get, int status, const char *response, char *out, size_t out_len);

/* ---- face.c timers (LVGL task) ------------------------------------------ */

void groky_alerts_timer_saved(const char *id, int64_t target_epoch, int seconds);
void groky_alerts_timer_cleared(const char *id);
void groky_alerts_timers_cleared(void);
/* Timers from before a reboot, once the clock is valid; one per call. */
bool groky_alerts_take_timer(char *id, size_t id_len, int64_t *target_epoch, int *seconds);

/* ---- LVGL tick and gestures -------------------------------------------- */

typedef struct {
    bool alarm_ringing;
} groky_alerts_view_t;

void groky_alerts_tick(int voice_state, groky_alerts_view_t *view);
/* Single tap: snooze a ringing alarm. False otherwise (the tap does what
 * it did). voice_state is unused. */
bool groky_alerts_alarm_ringing(void);
bool groky_alerts_tap(int voice_state);
/* Double tap: dismiss a ringing or snoozed alarm. False otherwise (DND
 * toggle). voice_state is unused. */
bool groky_alerts_double_tap(int voice_state);
/* One-finger long press: dismiss a ringing or snoozed alarm. */
bool groky_alerts_long_press(void);
