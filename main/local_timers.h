#pragma once

/* Local mode (docs/LOCAL_MODE.md): voice timers on Groky itself.
 *
 * The voice tools set_timer, cancel_timer and list_timers are answered
 * here (timers_local is always on). The countdown is the face's own timer
 * ring, started with a "show" frame of type "timer", and the voice model
 * gets a JSON answer with a function_call_output line.
 *
 * Pure rules, no ESP-IDF: tested on the host by tests/test_local_timers.c.
 * main/local_mode_esp.c owns the table, the clock and the face calls. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Limits: 1 s .. 24 h. */
#define LOCAL_TIMER_SECONDS_MIN 1
#define LOCAL_TIMER_SECONDS_MAX 86400
/* The face keeps 47 bytes of a label (timer_slot_t label[48]). */
#define LOCAL_TIMER_LABEL_MAX 48
/* Ids are 8 lowercase hex digits. */
#define LOCAL_TIMER_ID_MAX 9
/* Timers set by voice and still cancellable here (oldest is replaced). */
#define LOCAL_TIMER_SLOTS 8
/* Below this the wall clock is not set (SNTP), and the face cannot count a
 * "started_at" timer down: set_timer then fails with a short line. */
#define LOCAL_TIMER_WALL_MIN 1700000000LL
/* Big enough for local_timer_set_json() with the longest label. */
#define LOCAL_TIMER_JSON_MAX 1024

/* set_timer's checks. seconds in 1..86400, else "seconds"; the
 * label trimmed of spaces, non-empty, else "label". On success returns NULL
 * and label_out holds the trimmed label, clipped on a UTF-8 boundary to
 * LOCAL_TIMER_LABEL_MAX - 1 bytes (what the face shows). */
const char *local_timer_check(const char *label, int seconds, char *label_out, size_t cap);

/* "%08x" of rnd: a timer id. */
void local_timer_id(uint32_t rnd, char out[LOCAL_TIMER_ID_MAX]);

/* The spoken duration: "45 seconds", "1 minute", "5 minutes",
 * "2 minutes and 5 seconds". Returns the length or -1. */
int local_timer_duration(int seconds, char *out, size_t cap);

/* The face frame:
 * {"v":1,"type":"timer","id":..,"label":..,"seconds":N,"started_at":T,"priority":"normal"}
 * Returns the length or -1. */
int local_timer_show_json(const char *id, const char *label, int seconds, int64_t started_at, char *out,
                          size_t cap);

/* {"v":1,"type":"clear","id":..}: takes the timer off the face. */
int local_timer_clear_json(const char *id, char *out, size_t cap);

/* What set_timer returns:
 * {"id":..,"timer":{<show>,"remaining_s":N,"device":"groky"},"message":{<show>},
 *  "function_call_output":"Timer '<label>' is set for <duration>. Tell the person that, in one short sentence."}
 * Returns the length or -1. */
int local_timer_set_json(const char *id, const char *label, int seconds, int64_t started_at, int64_t now,
                         char *out, size_t cap);

/* What cancel_timer returns:
 * {"ok":true,"id":..,"function_call_output":"Cancelled the <label> timer. Say that briefly."} */
int local_timer_cancel_json(const char *id, const char *label, char *out, size_t cap);

/* A refused set_timer, 400 body: {"error":"seconds"|"label"}. */
int local_timer_error_json(const char *error, char *out, size_t cap);

/* ---- the ids this Groky handed out ------------------------------------ */

typedef struct {
    bool on;
    char id[LOCAL_TIMER_ID_MAX];
    char label[LOCAL_TIMER_LABEL_MAX];
    int64_t deadline; /* wall seconds */
} local_timer_slot_t;

typedef struct {
    local_timer_slot_t slot[LOCAL_TIMER_SLOTS];
} local_timer_table_t;

/* Remember a timer: a free slot, else the one with the oldest deadline.
 * False on a bad argument or an id already in the table. */
bool local_timer_table_add(local_timer_table_t *t, const char *id, const char *label, int64_t deadline);

/* The slot for id, or NULL. A timer that already rang can
 * still be cancelled (that clears it off the face). */
const local_timer_slot_t *local_timer_table_find(const local_timer_table_t *t, const char *id);

/* Forget id; copies its label to label_out (may be NULL). False if unknown. */
bool local_timer_table_remove(local_timer_table_t *t, const char *id, char *label_out, size_t cap);

#ifdef __cplusplus
}
#endif

/* ---- cancel by name, list, and timer requests sent to Grok Bot --------- */

typedef enum {
    LOCAL_TIMER_PICK_NONE = 0,  /* nothing matched */
    LOCAL_TIMER_PICK_ONE,       /* exactly one timer matched */
    LOCAL_TIMER_PICK_MANY,      /* several could match; ask which */
    LOCAL_TIMER_PICK_NOT_LOCAL, /* an 8-hex id this Groky did not hand out */
} local_timer_pick_t;

/* Which local timer a cancel means. query may be the 8-hex id, the label
 * (any case; "the", "my" and a trailing "timer" are ignored), or empty /
 * "timer" / "it" for the only timer. Only timers that have not rung yet
 * (deadline > now) are cancelled by name or as the only one; a ringing
 * one is stopped by a tap. An exact id still matches a timer that rang. */
local_timer_pick_t local_timer_table_pick(const local_timer_table_t *t, const char *query, int64_t now,
                                         char id_out[LOCAL_TIMER_ID_MAX], char *label_out, size_t cap);

/* How many timers are still counting down (deadline > now). */
int local_timer_table_running(const local_timer_table_t *t, int64_t now);

/* {"timers":[{"id":..,"label":..,"remaining_s":N}...],"function_call_output":"..."}
 * listing the timers still counting down. */
int local_timer_list_json(const local_timer_table_t *t, int64_t now, char *out, size_t cap);

/* A cancel that matched nothing, or several: {"ok":false,"error":..,
 * "function_call_output":"..."}. many: several timers could match. */
int local_timer_cancel_miss_json(const local_timer_table_t *t, int64_t now, bool many, char *out, size_t cap);

typedef enum {
    LOCAL_TIMER_REQ_NONE = 0,
    LOCAL_TIMER_REQ_CANCEL,
    LOCAL_TIMER_REQ_LIST,
} local_timer_req_t;

/* An ask_grok_bot request that is really about Groky's own timers:
 * "cancel the pasta timer" -> CANCEL with target "pasta"; "cancel my
 * timer" -> CANCEL with target ""; "what timers are running" -> LIST.
 * Anything else (reminders, alarms, setting a timer, longer requests) is
 * NONE and goes to Grok Bot as before. */
local_timer_req_t local_timer_request_kind(const char *request, char *target, size_t cap);

/* Appended to the voice session instructions: use the timer tools for
 * timers, never ask_grok_bot. */
extern const char LOCAL_TIMER_INSTRUCTIONS[];
