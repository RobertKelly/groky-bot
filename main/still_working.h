#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Still-working updates: while a Grok Bot answer is on its way, Groky says
 * a short line so the person knows it has not forgotten. Pure C, no ESP-IDF
 * types, so the host tests compile this file (tests/test_still_working.c).
 *
 * - At most two updates per accepted ask: the first STILL_WORKING_FIRST_MS
 *   after the ask was accepted, the second STILL_WORKING_SECOND_MS after it.
 * - None once the answer arrived (queued, deferred or playing) or is no
 *   longer awaited (it played, was cancelled, or the 60 s wait ran out).
 * - An update is only said when the moment is clear: no session, the person
 *   talking, a reply, thinking, playback, a waiting /speak line or a queued
 *   message all hold it. A slot still not clear STILL_WORKING_GRACE_MS after
 *   its time is skipped, not said late.
 * - A new accepted ask restarts the schedule.
 *
 * The lines carry the GROKY_SAY: tag so they go out as a verbatim
 * force_message, like a callback answer. They never count as the answer:
 * the caller sends them on its own path, not through the answer path. */

#define STILL_WORKING_FIRST_MS 8000
#define STILL_WORKING_SECOND_MS 22000
#define STILL_WORKING_GRACE_MS 6000
#define STILL_WORKING_MAX 2

#define STILL_WORKING_FIRST_LINE "GROKY_SAY: Still checking."
#define STILL_WORKING_SECOND_LINE "GROKY_SAY: Almost there."

typedef struct {
    bool armed;      /* an ask is out and updates may still come */
    int64_t ask_us;  /* when the ask was accepted */
    int next;        /* the next slot, 0 .. STILL_WORKING_MAX */
} still_working_t;

typedef struct {
    bool awaiting;         /* the Grok Bot answer is still awaited */
    bool answer_in;        /* the answer arrived: queued, deferred or playing */
    bool session_ready;    /* the realtime session is up */
    bool person_talking;   /* the person is speaking */
    bool reply_busy;       /* thinking, a response live, playback, a tool reply owed */
    bool spoken_waiting;   /* a deferred /speak line waits */
    bool outbound_waiting; /* a text turn or other message is queued */
} still_working_in_t;

/* Not armed: no updates. */
void still_working_init(still_working_t *sw);

/* A new ask was accepted at now_us: the schedule starts over. */
void still_working_arm(still_working_t *sw, int64_t now_us);

/* The answer arrived (or the ask is over): no further updates. */
void still_working_cancel(still_working_t *sw);

/* The line to say now, or NULL. A returned line is counted as said. */
const char *still_working_due(still_working_t *sw, int64_t now_us, const still_working_in_t *in);
